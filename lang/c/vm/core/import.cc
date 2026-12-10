/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Module loading: import instructions, imported-module init, code
// registration with constant-pool stabilization, name interning and
// module preloading, extracted verbatim from vm.cc.
#include "vm/vm.h"
#include "common/logger.h"
#include "common/path_utf8.h"
#include "compiler/cache/module_path.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <unordered_map>
#include <vector>

namespace lang {
namespace vm {

// Canonicalize a module file path for dedup/registration keys. Non-throwing:
// on any filesystem error fall back to the input string (the key stays
// stable per input value, which is all the dedup map needs).
static std::string CanonicalPathKey(const std::string &pathStr) {
  std::error_code ec;
  std::filesystem::path canon = std::filesystem::weakly_canonical(Utf8ToPath(pathStr), ec);
  if (ec) {
    return pathStr;
  }
  std::string key = PathToU8(canon);
#if defined(__APPLE__) || defined(_WIN32)
  // Case-insensitive filesystems (APFS default, NTFS): fold the dedup key
  // so 'mod' and 'Mod' resolve to one instance instead of two namespaces
  // backed by the same physical file.
  std::transform(key.begin(), key.end(), key.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
  return key;
}

void VM::InstImportModule(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  size_t constIdx = static_cast<size_t>(packed >> 20);
  size_t pairCount = static_cast<size_t>(packed & 0xFFFFFULL);
  size_t argsSize = pairCount * 2;

  // Step 1: Load module by name from constant pool
  const auto &constVal = consts()[static_cast<size_t>(constIdx)];
  if (constVal.type != ConstType_str || constVal.value.str == nullptr) {
    throw RuntimeError("ImportModule expects string constant for module name", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const std::string moduleName(constVal.value.str);

  // Imports mutate the registry, the path-dedup map and the shared code pool
  // while workers may execute imports concurrently: serialize the whole
  // instruction. The module body itself runs AFTER this function returns, so
  // the lock never spans user code. Parking an in-flight waiter releases the
  // lock first (CoroBlock must never run under it), hence the unique_lock.
  std::unique_lock<std::mutex> importLock(moduleImportMutex_);

  // A previous initialization of this module threw: report the failure
  // instead of re-executing the module body (side effects would replay).
  if (failedModuleNames_.find(moduleName) != failedModuleNames_.end()) {
    throw ImportError("module '" + moduleName + "' failed during a previous initialization and cannot be re-imported",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Check if module is already loaded in registry
  size_t moduleCodeIndex = 0;
  auto it = moduleRegistry_.find(moduleName);
  if (it != moduleRegistry_.end()) {
    moduleCodeIndex = it->second;
    LOG_D << "Module '" << moduleName << "' already loaded at index " << moduleCodeIndex;
    // In-flight initialization wait: the registry lists the codes at load
    // time (bootstrap preload included), but the namespace cache is written
    // only when the body frame retires. Park ONLY while a body is actually
    // executing (moduleInitPending_); a registry hit with no body in flight
    // is the post-initializer-import shape, whose plain import runs its own
    // body below. Parking unconditionally would deadlock the first import of
    // every statically preloaded module: the pending count is zero, and no
    // completion would ever wake the parker.
    if (pairCount == 0) {
      auto pendingIter = moduleInitPending_.find(moduleCodeIndex);
      if (moduleCache_.find(moduleCodeIndex) == moduleCache_.end() && pendingIter != moduleInitPending_.end() &&
          pendingIter->second > 0) {
        HeapFrame *self = E().currentCoro_;
        if (self == nullptr) {
          // No coroutine to park: the embedder/main context cannot yield and
          // would otherwise push a duplicate body. Fail loudly with the same
          // contract as a blocking channel send from that context.
          importLock.unlock();
          throw RuntimeError("import of module '" + moduleName +
                               "' would block the main coroutine: its body is still initializing on another coroutine",
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        moduleInitWaiters_[moduleCodeIndex].push_back(self);
        importLock.unlock();
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] mod-import-park mod=%s code=%zu hf=%p id=%llu\n", moduleName.c_str(),
                       moduleCodeIndex, (void *)self, (unsigned long long)self->logCoroId);
        }
        try {
          CoroBlock(self);
        } catch (...) {
          // The park refused (nested native callback): drop the waiter entry
          // so the completion wake never touches this frame again.
          std::lock_guard<std::mutex> relock(moduleImportMutex_);
          auto &queue = moduleInitWaiters_[moduleCodeIndex];
          queue.erase(std::remove(queue.begin(), queue.end(), self), queue.end());
          throw;
        }
        // Rewind to this import instruction: the slice-end save captures the
        // frame pc as-is, and the yielding-native-call layer that rewinds for
        // intrinsics never runs for a plain instruction. Without the rewind
        // the wake resumes PAST the import and the binding store pops an empty
        // operand stack.
        E().frame_->pc -= 1;
        E().AnchorIP();
        // Parked: coroYieldRequested_ ends this slice, and the wake
        // re-dispatches into this import's cache-hit path.
        return;
      }
    }
  } else {
    // Module not yet loaded - compile/load dynamically
    std::string currentSourcePath = codes_[E().frame_->code].name;
    if (currentSourcePath.empty() || codes_[E().frame_->code].type != CodeModule) {
      currentSourcePath = filename_;
    }
    std::string entryDir = nativeModuleLoader_.GetEntryDirectory();
    std::string moduleFile;
    // Entry-escaped modules carry a "__alc_parent_dir__" canonical id that the
    // name-based search cannot resolve; anchor them at the run's entry dir.
    if (compiler::IsEntryEscapedModule(moduleName)) {
      moduleFile = compiler::ResolveEntryModuleFile(moduleName, entryDir);
    }
    if (moduleFile.empty()) {
      moduleFile = nativeModuleLoader_.FindModuleFile(moduleName, currentSourcePath);
    }
    // A native shared library must never reach the lexer below: bytecode from
    // a mismatched compiler (e.g. a stale .alc with shifted opcode values)
    // would feed the ELF/Mach-O bytes into the lexer and fail with a cryptic
    // "unrecognized character". The compiler only emits ImportModule for .al
    // sources, so reaching a native lib here means stale or drifted bytecode.
    if (!moduleFile.empty()) {
      static constexpr const char *kNativeLibExts[] = {".so", ".dylib", ".dll"};
      for (const char *ext : kNativeLibExts) {
        const size_t extLen = std::char_traits<char>::length(ext);
        if (moduleFile.size() >= extLen && moduleFile.compare(moduleFile.size() - extLen, extLen, ext) == 0) {
          throw ImportError("module '" + moduleName + "' resolved to native library '" + moduleFile +
                              "' but was imported as bytecode module; stale .alc cache? Rebuild to regenerate it",
                            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
      }
    }
    // Check if FindModuleFile returned a .alc file - load bytecode directly
    if (!moduleFile.empty() && moduleFile.size() >= 4 && moduleFile.substr(moduleFile.size() - 4) == ".alc") {
      moduleCodeIndex = LoadAlcBytecode(moduleFile, moduleName);
      if (moduleCodeIndex != 0) {
        LOG_D << "Module '" << moduleName << "' loaded from pre-compiled .alc: " << moduleFile;
        InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
        return;
      }
      throw ImportError("failed to load pre-compiled .alc module '" + moduleName + "'", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (moduleFile.empty()) {
      // No .al source found - try standalone .alc search (for bundle/cache-only execution)
      std::string alcFile = nativeModuleLoader_.FindAlcModuleFile(moduleName, currentSourcePath);
      if (alcFile.empty()) {
        // Also try standard .alc/ cache structure (GetCachePath-style, basename)
        compiler::BytecodeCache pathCache;
        alcFile = pathCache.GetCachePath(moduleName, currentSourcePath, nativeModuleLoader_.GetEntryDirectory());
        std::error_code existsEc;
        if (!std::filesystem::exists(Utf8ToPath(alcFile), existsEc) || existsEc) {
          alcFile.clear();
        }
      }
      if (!alcFile.empty()) {
        moduleCodeIndex = LoadAlcBytecode(alcFile, moduleName);
        if (moduleCodeIndex != 0) {
          LOG_D << "Module '" << moduleName << "' loaded from standalone .alc: " << alcFile;
          InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
          return;
        }
      }
      throw ImportError("module '" + moduleName + "' not found", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
    }

    // Dedup by canonical file path: check if same .al file was already loaded under a different name
    {
      std::string canonicalPath = CanonicalPathKey(moduleFile);
      auto pathIter = moduleSourcePathToIndex_.find(canonicalPath);
      if (pathIter != moduleSourcePathToIndex_.end()) {
        moduleCodeIndex = pathIter->second;
        moduleRegistry_[moduleName] = moduleCodeIndex;
        LOG_D << "Module '" << moduleName << "' reuses already-loaded file '" << canonicalPath << "' at index "
              << moduleCodeIndex;
      }
    }
    if (moduleCodeIndex != 0) {
      InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
      return;
    }

    // Try loading from .alc cache first
    compiler::BytecodeCache pathCache;
    std::string vmEntryDir = nativeModuleLoader_.GetEntryDirectory();
    std::string cachePath = pathCache.GetCachePath(moduleName, moduleFile, vmEntryDir);
    moduleCodeIndex = LoadAlcBytecode(cachePath, moduleName, moduleFile, vmEntryDir);
    if (moduleCodeIndex != 0) {
      LOG_D << "Loaded module '" << moduleName << "' from .alc cache: " << cachePath;
    }

    if (moduleCodeIndex == 0) {
      // Cache miss - compile from source
      // The Compiler must stay alive until LoadModuleCodes completes, because
      // StabilizeConstants reads const char* pointers from the Compiler's importedStringPool_.
      lexer::Lexer moduleLexer(moduleFile);
      parser::Parser moduleParser(&moduleLexer);
      moduleParser.ParseCode();
      compiler::Compiler moduleCompiler(&moduleParser, false, false, true, true);
      if (!vmEntryDir.empty()) {
        // Anchor canonical module ids at the run's entry dir so the ids emitted
        // here match those produced by the top-level compile of the program.
        moduleCompiler.SetEntryDirectory(vmEntryDir);
        moduleCompiler.AddModuleImportPath(vmEntryDir);
      }
      moduleCompiler.Compile();

      // Save to cache before loading (uses Compiler's codes directly, still valid)
      const std::vector<Code> moduleCodesSnapshot(moduleCompiler.codes().begin(), moduleCompiler.codes().end());
      if (!moduleCodesSnapshot.empty()) {
        compiler::BytecodeCache saveCache;
        std::string savePath = saveCache.GetCachePath(moduleName, moduleFile, vmEntryDir);
        compiler::CacheDepContext depContext;
        depContext.entryDir = vmEntryDir;
        depContext.closureEntries = &moduleCompiler.moduleClosureEntries();
        saveCache.Save(savePath, moduleCodesSnapshot, moduleName, moduleFile, moduleCompiler.warnings(), depContext);
        LOG_D << "Saved module '" << moduleName << "' to .alc cache: " << savePath;
      }

      moduleCodeIndex = LoadModuleCodes(moduleCodesSnapshot, moduleName);
      LOG_D << "Module '" << moduleName << "' compiled from source at index " << moduleCodeIndex;
    }

    // Register file path for future dedup checks
    if (moduleCodeIndex != 0 && !moduleFile.empty()) {
      moduleSourcePathToIndex_[CanonicalPathKey(moduleFile)] = moduleCodeIndex;
    }
  }

  InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
}

void VM::RetireModuleInit(size_t codeIndex) {
  std::vector<HeapFrame *> waiters;
  {
    std::lock_guard<std::mutex> lock(moduleImportMutex_);
    auto pendingIter = moduleInitPending_.find(codeIndex);
    if (pendingIter != moduleInitPending_.end() && pendingIter->second > 0) {
      --pendingIter->second;
      if (pendingIter->second == 0) {
        moduleInitPending_.erase(pendingIter);
      }
    }
    auto waitIter = moduleInitWaiters_.find(codeIndex);
    if (waitIter == moduleInitWaiters_.end()) {
      return;
    }
    waiters = std::move(waitIter->second);
    moduleInitWaiters_.erase(waitIter);
  }
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] mod-import-retire code=%zu wake=%zu\n", codeIndex, waiters.size());
  }
  // Wake outside the mutex: CoroUnblock takes its own locks and the waiters
  // re-dispatch into InstImportModule, which takes the mutex again.
  for (HeapFrame *hf : waiters) {
    CoroUnblock(hf, nullptr);
  }
}

void VM::InitImportedModule(size_t moduleCodeIndex, const std::string &moduleName, size_t pairCount, size_t argsSize) {
  // Pop initializer pairs from stack
  std::vector<Slot> initArgs(argsSize);
  if (argsSize > 0) {
    if (CurrentStack().Size() < argsSize) {
      throw RuntimeError("not enough slots for ImportModule initializer args", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    auto argStartIndex = CurrentStack().Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      initArgs[i] = CurrentStack()[argStartIndex + i];
    }
    CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  }

  // Initialize module and push namespace result
  if (pairCount == 0) {
    auto cachedIter = moduleCache_.find(moduleCodeIndex);
    if (cachedIter != moduleCache_.end()) {
      CurrentStack().EmplaceBack(cachedIter->second);
      LOG_D << "Reused module namespace: " << moduleName;
      return;
    }
  }

  Object *namespaceObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  // Structural anchor for the trial-deletion collector (see kModuleNsFlag):
  // namespaces live for the VM lifetime - pairCount>0 imports are NOT cached
  // in moduleCache_, so without the anchor their only real refs sit inside
  // GC nodes and one wrong island verdict reclaimed the whole import graph.
  namespaceObj->header.sweepGrace.fetch_or(kModuleNsFlag, std::memory_order_relaxed);
  namespaceObj->className = moduleName;
  namespaceObj->classCodeIndex = moduleCodeIndex;

  E().frame_ = PushFrame(moduleCodeIndex);
  E().frame_->type = CodeModule;
  E().frame_->moduleObject = namespaceObj;
  E().frame_->returnModuleToCaller = true;
  E().frame_->cacheModule = (pairCount == 0);
  // The body starts executing when this returns; count it as in-flight so
  // concurrent plain imports park until the frame retires (any pairCount -
  // an initializer import's body also blocks a plain import's view of the
  // module, even though it will not write the namespace cache).
  ++moduleInitPending_[moduleCodeIndex];

  for (size_t i = 0; i < pairCount; ++i) {
    const auto &nameSlot = initArgs[i * 2];
    const auto &valueSlot = initArgs[i * 2 + 1];
    if (nameSlot.Type() != SlotString) {
      throw TypeError("module initializer name must be string", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    E().frame_->InitializerOverrides()[nameSlot.GetString()->c_str()] = valueSlot;
  }

  E().AnchorIP();

  LOG_D << "Executing module namespace: " << moduleName << " with " << pairCount << " initializer overrides";
}

size_t VM::LoadModuleCodes(const std::vector<Code> &moduleCodes, const std::string &moduleName) {
  if (moduleCodes.empty()) {
    throw ImportError("module '" + moduleName + "' has no compiled codes", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }

  size_t baseIdx = codes_.size();

  // Append module codes to codes_ (deep copy with index remapping)
  size_t moduleSize = moduleCodes.size();
  for (size_t i = 0; i < moduleSize; ++i) {
    const auto &src = moduleCodes[i];
    Code dst;
    dst.type = src.type;
    // Normalize path fields to resolve ../ segments - ensures consistent
    // filename() across all VM consumers (error messages, breakpoint matching,
    // module resolution) regardless of how the path entered the system.
    // Only module codes carry a path in name; class/function codes have plain
    // names ("P", "P::Get") that must not be turned into cwd-relative paths.
    dst.name = src.type == CodeModule ? CanonicalPathKey(src.name) : src.name;
    dst.symbols = src.symbols;
    dst.symbolIndex = src.symbolIndex;
    dst.baseClassNames = src.baseClassNames;

    // Remap methodTable (values are code indices, module-local to absolute)
    for (const auto &kv : src.methodTable) {
      dst.methodTable[kv.first] = kv.second + baseIdx;
    }

    // Remap parentClassCodeIndex
    dst.parentClassCodeIndex = src.parentClassCodeIndex + baseIdx;

    // Copy constants, stabilizing string pointers into VM's stringPool_
    dst.constants = src.constants;
    StabilizeConstants(dst.constants);

    // Copy instructions with remapping
    dst.insts = src.insts;
    for (auto &inst : dst.insts) {
      if (inst.inst == Inst_DefineFunc || inst.inst == Inst_DefineGraph || inst.inst == Inst_DefineClass ||
          inst.inst == Inst_EnterBlock) {
        inst.offset += baseIdx;
      } else if (inst.inst == Inst_CallDirect) {
        uint64_t packed = static_cast<uint64_t>(inst.offset);
        size_t codeIdx = static_cast<size_t>(packed >> 32);
        size_t argsSize = static_cast<size_t>(packed & 0xFFFFFFFFULL);
        inst.offset =
          static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) | static_cast<uint64_t>(argsSize));
      } else if (inst.inst == Inst_CallDirectLocalConstSub) {
        uint64_t packed = static_cast<uint64_t>(inst.offset);
        size_t codeIdx = static_cast<size_t>(packed >> 32);
        size_t localIdx = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
        size_t constIdx = static_cast<size_t>(packed & 0xFFFFULL);
        inst.offset = static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) |
                                           (static_cast<uint64_t>(localIdx) << 16) | static_cast<uint64_t>(constIdx));
      }
    }

    dst.argNames = src.argNames;
    dst.argIndexes = src.argIndexes;
    dst.argTypes = src.argTypes;
    dst.varTypes = src.varTypes;
    dst.varAnnotations = src.varAnnotations;
    dst.argDefaults = src.argDefaults;
    StabilizeConstants(dst.argDefaults);
    dst.sourceFile = CanonicalPathKey(src.sourceFile);
    dst.returnType = src.returnType;
    dst.freeVarNames = src.freeVarNames;
    dst.freeVarSources = src.freeVarSources;
    dst.symbolPrivate = src.symbolPrivate;
    dst.blockScopedSyms = src.blockScopedSyms;
    dst.privateMethods = src.privateMethods;
    // Generator flag: without it, generator methods in imported modules are
    // called as plain functions and return void at the first yield.
    dst.isGenerator = src.isGenerator;
    // Class member name sets and flat-attribute mappings: keep imported class
    // codes behaviorally identical to in-memory ones (method/attr
    // classification, LoadAttrImm flat-index resolution).
    dst.classMethodNames = src.classMethodNames;
    dst.classAttrNames = src.classAttrNames;
    dst.classWeakAttrNames = src.classWeakAttrNames;
    dst.classGetterNames = src.classGetterNames;
    dst.classSetterNames = src.classSetterNames;
    dst.attrNameToFlatIndex = src.attrNameToFlatIndex;
    dst.symIdxToFlatAttrIndex = src.symIdxToFlatAttrIndex;
    dst.classInitCacheable = src.classInitCacheable;

    codes_.push_back(std::move(dst));
  }

  // Register module in registry
  moduleRegistry_[moduleName] = baseIdx;

  LOG_D << "Loaded module '" << moduleName << "' codes (" << moduleSize << " entries) at base index " << baseIdx;
  InternCodeSymbols(baseIdx);
  for (size_t ci = baseIdx; ci < codes_.size(); ci++) {
    PreInternCodeStringConstants(codes_[ci]);
  }
  return baseIdx;
}

void VM::StabilizeConstants(std::vector<Constant> &constants) {
  for (auto &cons : constants) {
    if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
      if (cons.value.str != nullptr) {
        cons.value.str = stringPool_.Intern(ConstantString(cons))->c_str();
        memdbg::ConstAuditAdd(cons.value.str);
      }
    } else if (cons.type == ConstType_bytes) {
      // Bytes payloads share the same lifetime hazard: the source pools (the
      // cache-load vector's StableVector chunks, or a dying module Compiler's
      // code string pools) are freed once module registration returns, while
      // the VM's constant pool keeps referencing the pointer. Re-point into
      // the interned pool; ConstantString honors strLen so embedded NULs
      // survive (and its strlen fallback matches what the runtime bytes
      // converters would read for constants that never recorded a length).
      if (cons.value.str != nullptr) {
        GcString *gs = stringPool_.Intern(ConstantString(cons));
        cons.value.str = gs->c_str();
        cons.strLen = gs->ByteLen();
        memdbg::ConstAuditAdd(cons.value.str);
      }
    } else if ((cons.type == ConstType_list || cons.type == ConstType_set || cons.type == ConstType_dict) &&
               cons.agg != nullptr) {
      // Container-literal defaults carry nested scalars with the same
      // pointer-lifetime hazard: re-point every nested str/bytes into the
      // VM's interned pool (the aggregate tree is shared across Code copies,
      // so one stabilization pass per Code suffices).
      StabilizeAggregate(cons.agg);
    }
  }
}

void VM::StabilizeAggregate(const std::shared_ptr<ConstantAggregate> &agg) {
  if (agg == nullptr) {
    return;
  }
  for (auto &item : agg->items) {
    if (item.type == ConstType_str || item.type == ConstType_fstr) {
      if (item.value.str != nullptr) {
        item.value.str = stringPool_.Intern(ConstantString(item))->c_str();
        memdbg::ConstAuditAdd(item.value.str);
      }
    } else if (item.type == ConstType_bytes) {
      if (item.value.str != nullptr) {
        GcString *gs = stringPool_.Intern(ConstantString(item));
        item.value.str = gs->c_str();
        item.strLen = gs->ByteLen();
        memdbg::ConstAuditAdd(item.value.str);
      }
    } else if ((item.type == ConstType_list || item.type == ConstType_set || item.type == ConstType_dict) &&
               item.agg != nullptr) {
      StabilizeAggregate(item.agg);
    }
  }
}

void VM::PreInternCodeStringConstants(Code &code) {
  code.constInternedGcStrings.clear();
  code.constInternedGcStrings.reserve(code.constants.size());
  for (auto &cons : code.constants) {
    if ((cons.type == ConstType_str || cons.type == ConstType_fstr) && cons.value.str != nullptr) {
      code.constInternedGcStrings.push_back(stringPool_.Intern(ConstantString(cons)));
    } else {
      code.constInternedGcStrings.push_back(nullptr);
    }
  }
}

GcString *VM::CachedTypeName(const char *name) {
  std::lock_guard<std::recursive_mutex> lock(lazyCacheMutex_);
  auto it = typeNameCache_.find(name);
  if (it != typeNameCache_.end()) {
    return it->second;
  }
  GcString *gs = stringPool_.Intern(name);
  typeNameCache_[name] = gs;
  return gs;
}

GcString *VM::SlotTypeName(SlotType t) {
  std::lock_guard<std::recursive_mutex> lock(lazyCacheMutex_);
  if (slotTypeNameCache_[t] == nullptr) {
    static const char *const names[] = {
      "invalid", "function", "graph",       "class",     "module",       "object",   "bool", "int",
      "float",   "str",      "bytes",       "ptr",       "tensor",       "void",     "ops",  "intrinsic",
      "type",    "coro",     "native_func", "exception", "native_class", "iterator",
    };
    slotTypeNameCache_[t] = stringPool_.Intern(names[t]);
  }
  return slotTypeNameCache_[t];
}

void VM::InitNameInternIds() {
  lenNameId_ = nameIntern_.Intern("len");
  byteLenNameId_ = nameIntern_.Intern("byteLen");
  nameAttrId_ = nameIntern_.Intern("name");
  resultAttrId_ = nameIntern_.Intern("result");
  doneAttrId_ = nameIntern_.Intern("done");
  stateAttrId_ = nameIntern_.Intern("state");
  messageAttrId_ = nameIntern_.Intern("message");
  filenameAttrId_ = nameIntern_.Intern("filename");
  linenoAttrId_ = nameIntern_.Intern("lineno");
  colStartAttrId_ = nameIntern_.Intern("colStart");
  colLenAttrId_ = nameIntern_.Intern("colLen");
  InternCodeSymbols(0);
}

void VM::InternCodeSymbols(size_t fromIdx) {
  for (size_t ci = fromIdx; ci < codes_.size(); ci++) {
    auto &code = codes_[ci];
    code.symInternIds.clear();
    code.symInternIds.reserve(code.symbols.size());
    for (const auto &sym : code.symbols) {
      uint32_t id = nameIntern_.Intern(sym);
      code.symInternIds.push_back(id);
    }
    code.symbolIndexFlat.Clear();
    for (const auto &kv : code.symbolIndex) {
      uint32_t id = nameIntern_.Intern(kv.first);
      code.symbolIndexFlat.Insert(id, kv.second);
    }
    code.methodTableFlat.Clear();
    for (const auto &kv : code.methodTable) {
      uint32_t id = nameIntern_.Intern(kv.first);
      code.methodTableFlat.Insert(id, kv.second);
    }
    // Rebuild attrNameToFlatIndex for class codes: not serialized in .alc cache,
    // so cache-loaded / bundle codes would otherwise miss the flat-index remap
    // used by inherited methods (multiple inheritance). Runtime remap caches are
    // also cleared here so they can never go stale if symbol pools are rebuilt.
    if (code.type == CodeClass) {
      code.attrNameToFlatIndex.clear();
      for (size_t si = 0; si < code.symbols.size(); ++si) {
        code.attrNameToFlatIndex[code.symbols[si]] = si;
      }
    }
    // Weak (`weak`-modifier) attribute mirror: interned name id -> 1. The
    // attr read/write hooks check this map to decide holder wrap/unwrap;
    // rebuilt per session like the other Flat maps (never serialized).
    code.weakAttrInternIds.Clear();
    for (const auto &wn : code.classWeakAttrNames) {
      code.weakAttrInternIds.Insert(nameIntern_.Intern(wn), 1);
    }
    // Property accessor dispatch mirrors: interned property name id -> flat
    // slot index of the hidden accessor closure (obj->flatAttrs). Rebuilt
    // per session like weakAttrInternIds; the read/write dispatch helpers
    // probe these maps first.
    code.getterSlotFlat.Clear();
    for (const auto &gn : code.classGetterNames) {
      auto flatIt = code.attrNameToFlatIndex.find("__get_" + gn);
      if (flatIt != code.attrNameToFlatIndex.end()) {
        code.getterSlotFlat.Insert(nameIntern_.Intern(gn), static_cast<uint32_t>(flatIt->second));
      }
    }
    code.setterSlotFlat.Clear();
    for (const auto &sn : code.classSetterNames) {
      auto flatIt = code.attrNameToFlatIndex.find("__set_" + sn);
      if (flatIt != code.attrNameToFlatIndex.end()) {
        code.setterSlotFlat.Insert(nameIntern_.Intern(sn), static_cast<uint32_t>(flatIt->second));
      }
    }
    code.attrRemapCache.Clear();
  }
}

void VM::PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap) {
  for (const auto &[moduleName, moduleCodes] : moduleCodesMap) {
    if (moduleRegistry_.count(moduleName)) {
      continue;  // Already loaded
    }
    size_t baseIdx = LoadModuleCodes(moduleCodes, moduleName);
    // Try to resolve file path and register for dedup checks
    std::string modFilePath = nativeModuleLoader_.FindAlModuleFile(moduleName, filename_);
    if (!modFilePath.empty()) {
      moduleSourcePathToIndex_[CanonicalPathKey(modFilePath)] = baseIdx;
    }
  }
}

// ---------------------------------------------------------------------------
// Module hot reload (issue-family): recompile + reinstall with state
// preservation. See the tofix record for the full design.
// ---------------------------------------------------------------------------
std::vector<compiler::Code> VM::CompileModuleSource(const std::string &moduleName, const std::string &sourcePath) {
  auto *evalLexer = new lexer::Lexer(sourcePath);
  auto *evalParser = new parser::Parser(evalLexer);
  try {
    evalParser->ParseCode();
  } catch (std::exception &ex) {
    delete evalParser;
    delete evalLexer;
    throw RuntimeError("reload: syntax error in '" + moduleName + "': " + ex.what(), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  auto *reloadCompiler = new compiler::Compiler(evalParser);
  std::string evalEntryDir = nativeModuleLoader_.GetEntryDirectory();
  if (!evalEntryDir.empty()) {
    reloadCompiler->SetEntryDirectory(evalEntryDir);
    reloadCompiler->AddModuleImportPath(evalEntryDir);
  }
  reloadCompiler->ImportSymbols(codes_[0].symbols);
  try {
    reloadCompiler->Compile();
  } catch (std::exception &ex) {
    delete reloadCompiler;
    delete evalParser;
    delete evalLexer;
    throw RuntimeError("reload: compile error in '" + moduleName + "': " + ex.what(), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  std::vector<compiler::Code> outCodes;
  for (const auto &c : reloadCompiler->codes()) {
    outCodes.push_back(c);
  }
  compiler::Compiler::StabilizeModuleCodes(outCodes);
  delete reloadCompiler;
  delete evalParser;
  delete evalLexer;
  return outCodes;
}

void VM::CheckModuleStructureCompatible(const std::vector<compiler::Code> &oldCodes,
                                        const std::vector<compiler::Code> &newCodes, const std::string &moduleName) {
  for (const auto &nc : newCodes) {
    if (nc.type != CodeClass) {
      continue;
    }
    const compiler::Code *old = nullptr;
    for (const auto &oc : oldCodes) {
      if (oc.type == CodeClass && oc.name == nc.name) {
        old = &oc;
        break;
      }
    }
    if (old == nullptr) {
      continue;
    }
    // Attr layout: the name sequence defines flatAttrs indexes consumed by
    // every existing instance -- a reordered/inserted attr misinterprets
    // old instances' slots. Method sets and weak halves ride the same gate.
    bool layoutSame = old->classAttrNames == nc.classAttrNames;
    if (layoutSame) {
      std::vector<std::string> oldAttrs;
      std::vector<std::string> newAttrs;
      for (const auto &sym : old->symbols) {
        if (old->classAttrNames.count(sym) > 0) {
          oldAttrs.push_back(sym);
        }
      }
      for (const auto &sym : nc.symbols) {
        if (nc.classAttrNames.count(sym) > 0) {
          newAttrs.push_back(sym);
        }
      }
      layoutSame = oldAttrs == newAttrs;
    }
    bool methodsSame = true;
    for (const auto &mn : nc.classMethodNames) {
      if (nc.name == old->name && old->classMethodNames.count(mn) == 0 && mn.rfind("__get_", 0) != 0 &&
          mn.rfind("__set_", 0) != 0) {
        methodsSame = false;
      }
    }
    if (!layoutSame || !methodsSame || old->classWeakAttrNames != nc.classWeakAttrNames ||
        old->baseClassNames != nc.baseClassNames) {
      throw RuntimeError("reload: class '" + nc.name + "' in module '" + moduleName +
                           "' changed structurally (attribute layout/method set/inheritance); "
                           "hot reload requires a restart to apply structural changes",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

void VM::ReloadModule(const std::string &moduleName) {
  if (moduleRegistry_.find(moduleName) == moduleRegistry_.end()) {
    throw RuntimeError("reload: module '" + moduleName + "' is not loaded", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const size_t oldBaseIdx = moduleRegistry_[moduleName];
  if (oldBaseIdx == 0) {
    throw RuntimeError("reload: the entry module cannot be hot-reloaded; restart instead", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (codes_[oldBaseIdx].type != CodeModule) {
    throw RuntimeError("reload: '" + moduleName + "' is not a bytecode module", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Source resolution (same shape as the import path's source branch).
  std::string sourcePath;
  for (const auto &kv : moduleSourcePathToIndex_) {
    if (kv.second == oldBaseIdx) {
      sourcePath = kv.first;
      break;
    }
  }
  if (sourcePath.empty()) {
    throw RuntimeError("reload: no source file recorded for module '" + moduleName +
                         "' (native or pre-compiled modules cannot be reloaded)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const size_t oldSize = [&]() {
    size_t end = codes_.size();
    for (size_t i = oldBaseIdx; i < codes_.size(); ++i) {
      if (codes_[i].type == CodeModule && i > oldBaseIdx) {
        end = i;
        break;
      }
    }
    return end - oldBaseIdx;
  }();

  std::vector<compiler::Code> oldCodes;
  for (size_t i = oldBaseIdx; i < oldBaseIdx + oldSize; ++i) {
    oldCodes.push_back(codes_[i]);
  }

  auto newCodes = CompileModuleSource(moduleName, sourcePath);
  CheckModuleStructureCompatible(oldCodes, newCodes, moduleName);

  // Namespace object (single instance keyed by the OLD base index).
  auto cacheIter = moduleCache_.find(oldBaseIdx);
  if (cacheIter == moduleCache_.end()) {
    throw RuntimeError("reload: module '" + moduleName + "' has no live namespace", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Copy the namespace slot out BEFORE LoadModuleCodes (the insert below may
  // rehash moduleCache_ and invalidate the iterator).
  Slot namespaceSlot = cacheIter->second;
  Object *namespaceObj = static_cast<Object *>(namespaceSlot.GetPtr());

  // Snapshot the namespace state (name id -> slot) for failure restore.
  std::unordered_map<uint32_t, Slot> stateSnapshot;
  {
    auto globalLock = LockGlobalVars();
    namespaceObj->attrs.ForEach([&](uint32_t key, Slot &value) { stateSnapshot[key] = value; });
  }

  // Append fresh codes (registry re-pointed inside).
  const size_t newBaseIdx = LoadModuleCodes(newCodes, moduleName);
  CheckModuleStructureCompatible(
    oldCodes, std::vector<compiler::Code>(codes_.begin() + newBaseIdx, codes_.begin() + newBaseIdx + newCodes.size()),
    moduleName);

  // Re-bind the module plumbing to the new revision.
  for (auto &kv : moduleSourcePathToIndex_) {
    if (kv.second == oldBaseIdx) {
      kv.second = newBaseIdx;
    }
  }
  moduleCache_.erase(oldBaseIdx);
  moduleCache_[newBaseIdx] = namespaceSlot;
  namespaceObj->classCodeIndex = newBaseIdx;
  classDefiningModule_[newBaseIdx] = namespaceObj;
  moduleInitPending_.erase(newBaseIdx);
  failedModuleNames_.erase(moduleName);

  // Body re-run against the existing namespace (state preserved): the frame
  // pushes here and the DISPATCH LOOP runs it (the same module-retire path
  // every import body uses). The reloadPreserveState flag makes the body's
  // stores fill-if-absent; the retire handler re-binds callables and pops
  // the failure snapshot.
  E().frame_ = PushFrame(newBaseIdx);
  E().frame_->type = CodeModule;
  E().frame_->moduleObject = namespaceObj;
  E().frame_->returnModuleToCaller = true;
  E().frame_->cacheModule = false;
  E().frame_->reloadPreserveState = true;
  reloadSnapshots_[namespaceObj] = std::move(stateSnapshot);
  reloadOldBaseByNs_[namespaceObj] = oldBaseIdx;
  ++moduleInitPending_[newBaseIdx];
  E().AnchorIP();
}

void VM::FinishReloadBody(Frame *frame) {
  Object *nsObj = frame->moduleObject;
  // Re-bind callables from the retired body frame: functions/classes/graphs
  // replace the namespace entries; every other attr keeps the preserved value.
  {
    auto globalLock = LockGlobalVars();
    const auto &modCode = codes_[frame->code];
    auto &vars = frame->vars;
    for (size_t vi = 0; vi < vars.size() && vi < modCode.symbols.size(); ++vi) {
      const Slot &v = vars[vi];
      if (std::getenv("AL_NM_DEBUG") != nullptr) {
        std::fprintf(stderr, "[REBIND] %s type=%d\n", modCode.symbols[vi].c_str(), static_cast<int>(v.Type()));
      }
      if (v.Type() == SlotFunction || v.Type() == SlotClass || v.Type() == SlotGraph) {
        const uint32_t nameId = SymInternId(frame->code, static_cast<ssize_t>(vi));
        nsObj->attrs.Insert(nameId, v);
      }
    }
  }
  reloadSnapshots_.erase(nsObj);
  reloadOldBaseByNs_.erase(nsObj);
  if (std::getenv("AL_NM_DEBUG") != nullptr) {
    uint32_t computeId = InternName("Compute");
    auto *found = nsObj->attrs.Find(computeId);
    std::fprintf(
      stderr, "[REBINDCHK] Compute in attrs=%d codeIdx=%zd (frameCode=%zu)\n", found != nullptr ? 1 : 0,
      found != nullptr && found->Type() == SlotFunction ? static_cast<ssize_t>(found->GetCallable()->codeIndex) : -1,
      frame->code);
  }
  LOG_D << "reload: module body re-run retired for code=" << frame->code;
}

void VM::RollbackReloadBody(Frame *frame) {
  Object *nsObj = frame->moduleObject;
  auto snapIter = reloadSnapshots_.find(nsObj);
  auto oldIter = reloadOldBaseByNs_.find(nsObj);
  if (snapIter == reloadSnapshots_.end() || oldIter == reloadOldBaseByNs_.end()) {
    return;
  }
  {
    auto globalLock = LockGlobalVars();
    nsObj->attrs.Clear();
    for (const auto &kv : snapIter->second) {
      nsObj->attrs.Insert(kv.first, kv.second);
    }
  }
  const size_t oldBaseIdx = oldIter->second;
  const std::string moduleName = nsObj->className;
  nsObj->classCodeIndex = oldBaseIdx;
  moduleRegistry_[moduleName] = oldBaseIdx;
  for (auto &kv : moduleSourcePathToIndex_) {
    if (kv.second > oldBaseIdx) {
      kv.second = oldBaseIdx;
    }
  }
  // The rollback driver re-keyed the cache to the failed base; restore the
  // namespace entry under the pre-reload base.
  auto cacheIter = moduleCache_.find(nsObj->classCodeIndex);
  Slot nsSlot = cacheIter != moduleCache_.end() ? cacheIter->second : Slot::MakeObject(nsObj);
  moduleCache_.erase(oldBaseIdx);
  moduleCache_[oldBaseIdx] = nsSlot;
  reloadSnapshots_.erase(nsObj);
  reloadOldBaseByNs_.erase(nsObj);
  failedModuleNames_.insert(moduleName);
  LOG_D << "reload: rolled back module '" << moduleName << "' to the previous revision";
}

}  // namespace vm
}  // namespace lang
