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

// Canonicalize a module file path for dedup/registration keys. Relative
// inputs anchor on the working directory first (fs.* semantics): libstdc++'s
// weakly_canonical keeps a relative input relative, so without the anchor a
// relative path would produce different keys on different standard
// libraries. Non-throwing: on any filesystem error fall back to the input
// string (the key stays stable per input value, which is all the dedup map
// needs).
std::string VM::CanonicalPathKey(const std::string &pathStr) {
  std::error_code ec;
  std::filesystem::path input = Utf8ToPath(pathStr);
  if (input.is_relative()) {
    std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec) {
      input = cwd / input;
    }
  }
  std::filesystem::path canon = std::filesystem::weakly_canonical(input, ec);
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
      // Cache miss - compile from source via the shared single-file compile.
      // The returned codes are self-contained (compiler-owned string pools
      // stabilized into per-Code storage), so the compiler may die on return.
      CompiledModuleSource compiled = CompileModuleSourceFile(moduleName, moduleFile, "");

      // Save to cache before loading (uses the stabilized codes directly).
      if (!compiled.codes.empty()) {
        compiler::BytecodeCache saveCache;
        std::string savePath = saveCache.GetCachePath(moduleName, moduleFile, vmEntryDir);
        compiler::CacheDepContext depContext;
        depContext.entryDir = vmEntryDir;
        depContext.closureEntries = &compiled.closureEntries;
        saveCache.Save(savePath, compiled.codes, moduleName, moduleFile, compiled.warnings, depContext);
        LOG_D << "Saved module '" << moduleName << "' to .alc cache: " << savePath;
      }

      moduleCodeIndex = LoadModuleCodes(compiled.codes, moduleName);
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

  // Serialize the base-index read and the appends against the other code
  // table writer (eval/exec, which holds no import lock). The InternCodeSymbols
  // call below takes this mutex itself (recursive), and the lazy-cache lock
  // nests inside it - the append mutex always comes first.
  size_t baseIdx = 0;
  const size_t moduleSize = moduleCodes.size();
  {
    std::lock_guard<std::recursive_mutex> appendLock(codesAppendMutex_);
    baseIdx = codes_.size();

    // Append module codes to codes_ (deep copy with index remapping)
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

GcString *VM::CachedCodeTypeName(Code &code) {
  GcString *cached = static_cast<GcString *>(code.typeNameObject_.Load());
  if (cached != nullptr) {
    return cached;
  }
  // CachedTypeName serializes the intern and is idempotent per text: every
  // concurrent first publisher gets the same pooled object, so whichever
  // publication wins stores an equal pointer.
  GcString *gs = CachedTypeName(code.name.c_str());
  code.typeNameObject_.Publish(gs);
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
  // The intern pass builds the per-code flat tables and the shared intern
  // pool; two code-table writers (import vs eval) previously ran it under
  // different mutexes and raced. It takes the append mutex itself so every
  // caller is covered (recursive: LoadModuleCodes holds it across its own
  // appends).
  std::lock_guard<std::recursive_mutex> internLock(codesAppendMutex_);
  if (codeInternStamp_.size() < codes_.size()) {
    codeInternStamp_.resize(codes_.size(), 0);
  }
  for (size_t ci = fromIdx; ci < codes_.size(); ci++) {
    auto &code = codes_[ci];
    // Skip codes whose symbol table has not grown since their tables were
    // built: the rebuild clears and rewrites tables that name-resolution
    // reads on every lookup, and a reachable code's tables must stay intact
    // at runtime. New codes (fresh stamp 0) and codes whose symbol pool
    // grew (the entry module seeding future evals) rebuild here; codes that
    // only ever append rebuild through the same path on their next pass.
    if (codeInternStamp_[ci] == code.symbols.size()) {
      continue;
    }
    // Append-only table update: the symbol pools are append-only (indices of
    // existing symbols never change), so a pass that only extends a pool
    // keeps the previous entries and adds the new tail. Clearing here would
    // tear tables that workers read on every name resolution; a full rebuild
    // happens only for fresh codes (stamp 0), whose tables nobody reads yet.
    if (code.symInternIds.size() < code.symbols.size()) {
      code.symInternIds.reserve(code.symbols.size());
      for (size_t si = code.symInternIds.size(); si < code.symbols.size(); si++) {
        code.symInternIds.push_back(nameIntern_.Intern(code.symbols[si]));
      }
    } else {
      code.symInternIds.clear();
      code.symInternIds.reserve(code.symbols.size());
      for (const auto &sym : code.symbols) {
        uint32_t id = nameIntern_.Intern(sym);
        code.symInternIds.push_back(id);
      }
    }
    // Reserve before inserting: DoInsert rehashes only when the bucket array
    // is completely full, and a rehash would tear the table for workers
    // resolving names concurrently. With capacity for the whole map the
    // inserts below only touch empty slots and existing values.
    code.symbolIndexFlat.Reserve(code.symbolIndex.size());
    for (const auto &kv : code.symbolIndex) {
      uint32_t id = nameIntern_.Intern(kv.first);
      code.symbolIndexFlat.Insert(id, kv.second);
    }
    code.methodTableFlat.Reserve(code.methodTable.size());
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
    // Property accessor dispatch mirrors: interned property name id -> the
    // dispatch handle. An accessor whose body captures free variables keeps
    // its per-instance closure: the handle is the hidden symbol's flat slot
    // index (obj->flatAttrs). A free-variable-less accessor has no symbol:
    // the handle is its Code index with kAccessorViaCodeFlag set, and the
    // dispatch resolves the shared per-class-code closure. Rebuilt per
    // session like weakAttrInternIds; the read/write dispatch helpers probe
    // these maps first.
    code.getterSlotFlat.Clear();
    for (const auto &gn : code.classGetterNames) {
      auto flatIt = code.attrNameToFlatIndex.find("__get_" + gn);
      if (flatIt != code.attrNameToFlatIndex.end()) {
        code.getterSlotFlat.Insert(nameIntern_.Intern(gn), static_cast<uint32_t>(flatIt->second));
      } else if (const auto *mt = code.methodTableFlat.Find(nameIntern_.Intern("__get_" + gn))) {
        code.getterSlotFlat.Insert(nameIntern_.Intern(gn), *mt | 0x80000000u);
      }
    }
    code.setterSlotFlat.Clear();
    for (const auto &sn : code.classSetterNames) {
      auto flatIt = code.attrNameToFlatIndex.find("__set_" + sn);
      if (flatIt != code.attrNameToFlatIndex.end()) {
        code.setterSlotFlat.Insert(nameIntern_.Intern(sn), static_cast<uint32_t>(flatIt->second));
      } else if (const auto *mt = code.methodTableFlat.Find(nameIntern_.Intern("__set_" + sn))) {
        code.setterSlotFlat.Insert(nameIntern_.Intern(sn), *mt | 0x80000000u);
      }
    }
    code.attrRemapCache.Clear();
    codeInternStamp_[ci] = code.symbols.size();
  }
}

void VM::PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap) {
  for (const auto &[moduleName, moduleCodes] : moduleCodesMap) {
    if (moduleRegistry_.count(moduleName)) {
      continue;  // Already loaded
    }
    size_t baseIdx = LoadModuleCodes(moduleCodes, moduleName);
    // Record the module's source path so the reload path form and file-based
    // dedup resolve. The compiler names a module code after its canonical
    // source file and LoadModuleCodes re-keys that name through
    // CanonicalPathKey, so the loaded module code's own name is the source
    // of truth - re-deriving the file from the module id (the previous
    // FindAlModuleFile probe) fails for entry-escaped ids and for modules
    // found on the module search path.
    if (baseIdx < codes_.size() && codes_[baseIdx].type == CodeModule) {
      const std::string &codeName = codes_[baseIdx].name;
      if (!codeName.empty() && codeName != moduleName) {
        moduleSourcePathToIndex_[codeName] = baseIdx;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Module hot reload: recompile one module and run its body again against
// the existing namespace. See reviews/issues/issue_458_module_hot_reload_20261210.md.
// ---------------------------------------------------------------------------
VM::CompiledModuleSource VM::CompileModuleSourceFile(const std::string &moduleName, const std::string &sourcePath,
                                                     const std::string &errorPrefix) {
  const std::string entryDir = nativeModuleLoader_.GetEntryDirectory();
  std::unique_ptr<lexer::Lexer> moduleLexer = std::make_unique<lexer::Lexer>(sourcePath);
  std::unique_ptr<parser::Parser> moduleParser = std::make_unique<parser::Parser>(moduleLexer.get());
  try {
    moduleParser->ParseCode();
  } catch (std::exception &ex) {
    if (errorPrefix.empty()) {
      throw;
    }
    throw RuntimeError(errorPrefix + "syntax error in '" + moduleName + "': " + ex.what(), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  std::unique_ptr<compiler::Compiler> moduleCompiler =
    std::make_unique<compiler::Compiler>(moduleParser.get(), false, false, true, true);
  if (!entryDir.empty()) {
    // Anchor canonical module ids at the run's entry dir so the ids emitted
    // here match those produced by the top-level compile of the program.
    moduleCompiler->SetEntryDirectory(entryDir);
    moduleCompiler->AddModuleImportPath(entryDir);
  }
  // Resolve the module's own imports against its directory too: a module
  // importing a sibling resolves the same way a compile-from-source does,
  // and the entry dir alone cannot see the module's own directory.
  std::string moduleDir = std::filesystem::path(sourcePath).parent_path().string();
  if (!moduleDir.empty()) {
    moduleCompiler->AddModuleImportPath(moduleDir);
  }
  try {
    moduleCompiler->Compile();
  } catch (std::exception &ex) {
    if (errorPrefix.empty()) {
      throw;
    }
    throw RuntimeError(errorPrefix + "compile error in '" + moduleName + "': " + ex.what(), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  CompiledModuleSource out;
  out.codes.reserve(moduleCompiler->codes().size());
  for (const auto &c : moduleCompiler->codes()) {
    out.codes.push_back(c);
  }
  // Stabilize compiler-owned string pointers into per-Code storage: the
  // codes stay valid after the compiler dies (the caller hands them to the
  // bytecode-cache save and to LoadModuleCodes, whose VM-side stabilization
  // re-points them into the VM pool idempotently).
  compiler::Compiler::StabilizeModuleCodes(out.codes);
  out.warnings = moduleCompiler->warnings();
  out.closureEntries = moduleCompiler->moduleClosureEntries();
  return out;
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
    // old instances' slots. Method sets compare in BOTH directions (a
    // removed method is as incompatible as an added one), and the accessor
    // name sets ride the same gate: an added/removed getter or setter
    // changes how reads/writes of that property dispatch.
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
    bool methodsSame = old->classMethodNames == nc.classMethodNames;
    bool accessorsSame = old->classGetterNames == nc.classGetterNames && old->classSetterNames == nc.classSetterNames;
    if (!layoutSame || !methodsSame || !accessorsSame || old->classWeakAttrNames != nc.classWeakAttrNames ||
        old->baseClassNames != nc.baseClassNames) {
      throw RuntimeError("reload: class '" + nc.name + "' in module '" + moduleName +
                           "' changed structurally (attribute layout/method set/accessor set/inheritance); "
                           "hot reload requires a restart to apply structural changes",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // A class present in the old version but missing from the new one is a
  // structural change too: the old generation's class value would stay in
  // the namespace with no new-generation definition, and every later binding
  // through the name diverges from the source. Symmetric with the
  // new-version walk above.
  for (const auto &oc : oldCodes) {
    if (oc.type != CodeClass) {
      continue;
    }
    bool found = false;
    for (const auto &nc : newCodes) {
      if (nc.type == CodeClass && nc.name == oc.name) {
        found = true;
        break;
      }
    }
    if (!found) {
      throw RuntimeError("reload: class '" + oc.name + "' in module '" + moduleName +
                           "' was removed (a deleted class is a structural change); "
                           "hot reload requires a restart to apply structural changes",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

std::string VM::ResolveLoadedModuleByPath(const std::string &arg) {
  auto resolveBaseToName = [this](size_t baseIdx) -> std::string {
    for (const auto &kv : moduleRegistry_) {
      if (kv.second == baseIdx) {
        return kv.first;
      }
    }
    return std::string();
  };
  auto it = moduleSourcePathToIndex_.find(CanonicalPathKey(arg));
  if (it != moduleSourcePathToIndex_.end()) {
    return resolveBaseToName(it->second);
  }
  if (arg.size() <= 3 || arg.compare(arg.size() - 3, 3, ".al") != 0) {
    it = moduleSourcePathToIndex_.find(CanonicalPathKey(arg + ".al"));
    if (it != moduleSourcePathToIndex_.end()) {
      return resolveBaseToName(it->second);
    }
  }
  // Literal ".." segments name an entry-relative module the way an import
  // statement writes it; the registry stores the encoded form.
  if (arg.find("..") != std::string::npos) {
    std::string encoded;
    size_t start = 0;
    while (start <= arg.size()) {
      size_t slash = arg.find('/', start);
      std::string seg = slash == std::string::npos ? arg.substr(start) : arg.substr(start, slash - start);
      if (seg == "..") {
        seg = compiler::kAlcParentMarker;
      } else if (seg == ".") {
        seg.clear();
      }
      if (!seg.empty()) {
        if (!encoded.empty()) {
          encoded += '/';
        }
        encoded += seg;
      }
      if (slash == std::string::npos) {
        break;
      }
      start = slash + 1;
    }
    auto nameIt = moduleRegistry_.find(encoded);
    if (nameIt != moduleRegistry_.end()) {
      return nameIt->first;
    }
  }
  return std::string();
}

void VM::ReloadModule(const std::string &moduleName) {
  // Serialize the registry/cache/path-map/pending mutations with the import
  // path (workers may reload while other coroutines import). Like an import,
  // the lock spans the compile and the frame push; the module body itself
  // runs after this function returns, so the lock never spans user code.
  std::lock_guard<std::mutex> importLock(moduleImportMutex_);
  // The argument is a canonical module name or a .al source file path. The
  // name form resolves directly; only when the name is unknown and the
  // argument looks like a path (a separator or a .al suffix) is it
  // canonicalized - relative paths anchor on the working directory, the same
  // rule fs.* uses - and matched against the loaded modules' recorded source
  // paths. Trying the name first keeps canonical ids with '/' separators
  // (sub/lib, __alc_parent_dir__/lib) working as names.
  std::string resolvedName = moduleName;
  if (moduleRegistry_.find(moduleName) == moduleRegistry_.end() &&
      (moduleName.find('/') != std::string::npos ||
       (moduleName.size() > 3 && moduleName.compare(moduleName.size() - 3, 3, ".al") == 0))) {
    resolvedName = ResolveLoadedModuleByPath(moduleName);
    if (resolvedName.empty()) {
      throw RuntimeError("reload: no loaded module matches source path '" + moduleName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // A bare name that no loaded module carries resolves the way an import of
  // that spelling would: first the entry file's directory, then the module
  // search path. Modules imported from outside the entry tree (a search-path
  // module's canonical id is the entry-relative encoded form, e.g.
  // __alc_parent_dir__/ext/plug) are therefore reloadable by the spelling
  // their import statement used.
  if (moduleRegistry_.find(resolvedName) == moduleRegistry_.end() && resolvedName.find('/') == std::string::npos &&
      !(resolvedName.size() > 3 && resolvedName.compare(resolvedName.size() - 3, 3, ".al") == 0)) {
    std::string importFile = nativeModuleLoader_.FindAlModuleFile(resolvedName, filename_);
    if (!importFile.empty()) {
      std::string byImport = ResolveLoadedModuleByPath(importFile);
      if (!byImport.empty()) {
        resolvedName = byImport;
      }
    }
  }
  const std::string &name = resolvedName;
  if (moduleRegistry_.find(name) == moduleRegistry_.end()) {
    throw RuntimeError("reload: module '" + name + "' is not loaded", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const size_t oldBaseIdx = moduleRegistry_[name];
  if (oldBaseIdx == 0) {
    throw RuntimeError("reload: the entry module cannot be hot-reloaded; restart instead", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (codes_[oldBaseIdx].type != CodeModule) {
    throw RuntimeError("reload: '" + name + "' is not a bytecode module", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  // A module body cannot reload itself: the body frame is still on the
  // stack, and re-running it from inside its own execution would replay the
  // body's side effects while the outer run is mid-flight. The pending
  // check extends the guard across coroutines: a body still initializing on
  // another worker (plain or reload) rejects the reload the same way.
  for (size_t d = E().frameDepth_; d > 0; --d) {
    const Frame &f = E().frameStack_[d - 1];
    if (f.type == CodeModule && f.moduleObject != nullptr && f.moduleObject->className == name) {
      throw RuntimeError("reload: module '" + name + "' cannot reload itself while its body is still running",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }
  auto pendingIter = moduleInitPending_.find(oldBaseIdx);
  if (pendingIter != moduleInitPending_.end() && pendingIter->second > 0) {
    throw RuntimeError("reload: module '" + name + "' is still initializing; retry after its body retires",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Source resolution: the path map is the primary record (written by
  // PreLoadModules and the import path); a module code's own name is the
  // fallback (it is the canonical source file for every source module).
  std::string sourcePath;
  for (const auto &kv : moduleSourcePathToIndex_) {
    if (kv.second == oldBaseIdx) {
      sourcePath = kv.first;
      break;
    }
  }
  if (sourcePath.empty() && codes_[oldBaseIdx].type == CodeModule) {
    const std::string &codeName = codes_[oldBaseIdx].name;
    if (!codeName.empty() && codeName != name) {
      sourcePath = codeName;
    }
  }
  if (sourcePath.empty()) {
    throw RuntimeError(
      "reload: no source file recorded for module '" + name + "' (native or pre-compiled modules cannot be reloaded)",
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

  CompiledModuleSource compiled = CompileModuleSourceFile(name, sourcePath, "reload: ");
  // The structural gate runs once, on the compiled codes, BEFORE anything is
  // installed (the installed copy is a remap of the same structure).
  CheckModuleStructureCompatible(oldCodes, compiled.codes, name);

  // Namespace object (single instance keyed by the OLD base index).
  auto cacheIter = moduleCache_.find(oldBaseIdx);
  if (cacheIter == moduleCache_.end()) {
    throw RuntimeError("reload: module '" + name + "' has no live namespace", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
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
  const size_t newBaseIdx = LoadModuleCodes(compiled.codes, name);

  // Re-bind the module plumbing to the new revision. Record every path key
  // moved off the old base so a rollback restores exactly these entries:
  // modules loaded later carry their own mappings and must keep them.
  std::vector<std::string> movedPathKeys;
  for (auto &kv : moduleSourcePathToIndex_) {
    if (kv.second == oldBaseIdx) {
      movedPathKeys.push_back(kv.first);
      kv.second = newBaseIdx;
    }
  }
  moduleCache_.erase(oldBaseIdx);
  moduleCache_[newBaseIdx] = namespaceSlot;
  namespaceObj->classCodeIndex = newBaseIdx;
  failedModuleNames_.erase(name);

  // Body re-run against the existing namespace (state preserved): the frame
  // pushes here and the DISPATCH LOOP runs it (the same module-retire path
  // every import body uses). The reloadPreserveState flag makes the body's
  // stores keep the values of names the namespace already holds; the retire
  // handler re-binds callables and pops the failure snapshot. The frame holds the namespace reference the exit
  // path releases (same ownership as an import body frame; the cache entry
  // moved above keeps its own).
  // Body-level registrations from the previous generation revoke here: the
  // body re-run legitimately re-executes registerExitHandler, and without
  // the revocation every reload accumulated one more exit invocation. The
  // namespace object is the stable identity across reloads, so the entries
  // tagged with it (any generation - the new body has not run yet) are
  // precisely the old body's registrations. Handlers registered outside the
  // module body carry no namespace tag and are untouched.
  RevokeExitHandlersForNs(namespaceObj, UINT64_MAX);
  exitHandlerGenByNs_[namespaceObj] += 1;

  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  E().frame_ = PushFrame(newBaseIdx);
  E().frame_->type = CodeModule;
  E().frame_->moduleObject = namespaceObj;
  E().frame_->returnModuleToCaller = true;
  E().frame_->cacheModule = false;
  E().frame_->reloadPreserveState = true;
  reloadSnapshots_[namespaceObj] = std::move(stateSnapshot);
  reloadOldBaseByNs_[namespaceObj] = oldBaseIdx;
  reloadMovedPathKeys_[namespaceObj] = std::move(movedPathKeys);
  ++moduleInitPending_[newBaseIdx];
  E().AnchorIP();
}

void VM::FinishReloadBody(Frame *frame) {
  Object *nsObj = frame->moduleObject;
  // The reload bookkeeping maps are shared VM state (concurrent reloads from
  // other coroutines mutate them under the import mutex).
  std::lock_guard<std::mutex> importLock(moduleImportMutex_);
  // Re-bind callables from the retired body frame: functions/classes/graphs
  // replace the namespace entries; every other attr keeps the preserved value.
  {
    auto globalLock = LockGlobalVars();
    const auto &modCode = codes_[frame->code];
    auto &vars = frame->vars;
    for (size_t vi = 0; vi < vars.size() && vi < modCode.symbols.size(); ++vi) {
      const Slot &v = vars[vi];
      if (v.Type() == SlotFunction || v.Type() == SlotClass || v.Type() == SlotGraph) {
        const uint32_t nameId = SymInternId(frame->code, static_cast<ssize_t>(vi));
        nsObj->attrs.Insert(nameId, v);
      }
    }
  }
  reloadSnapshots_.erase(nsObj);
  reloadOldBaseByNs_.erase(nsObj);
  reloadMovedPathKeys_.erase(nsObj);
  LOG_D << "reload: module body re-run retired for code=" << frame->code;
}

void VM::RollbackReloadBody(Frame *frame) {
  Object *nsObj = frame->moduleObject;
  std::lock_guard<std::mutex> importLock(moduleImportMutex_);
  auto snapIter = reloadSnapshots_.find(nsObj);
  auto oldIter = reloadOldBaseByNs_.find(nsObj);
  // The aborted body's registrations revoke with the rest of the rollback:
  // the generation counter bumps before the body re-runs, so entries tagged
  // with the bumped generation are exactly the failed body's registrations.
  auto genIter = exitHandlerGenByNs_.find(nsObj);
  if (genIter != exitHandlerGenByNs_.end() && genIter->second > 0) {
    RevokeExitHandlersForNs(nsObj, genIter->second);
    genIter->second -= 1;
  }
  if (snapIter == reloadSnapshots_.end() || oldIter == reloadOldBaseByNs_.end()) {
    return;
  }
  const size_t newBaseIdx = frame->code;
  const size_t oldBaseIdx = oldIter->second;
  const std::string moduleName = nsObj->className;
  {
    auto globalLock = LockGlobalVars();
    nsObj->attrs.Clear();
    for (const auto &kv : snapIter->second) {
      nsObj->attrs.Insert(kv.first, kv.second);
    }
  }
  nsObj->classCodeIndex = oldBaseIdx;
  moduleRegistry_[moduleName] = oldBaseIdx;
  // Restore only the path keys THIS reload moved off the old base: modules
  // loaded after the reload keep their own mappings.
  auto movedIter = reloadMovedPathKeys_.find(nsObj);
  if (movedIter != reloadMovedPathKeys_.end()) {
    for (const auto &key : movedIter->second) {
      auto pathIter = moduleSourcePathToIndex_.find(key);
      if (pathIter != moduleSourcePathToIndex_.end() && pathIter->second == newBaseIdx) {
        pathIter->second = oldBaseIdx;
      }
    }
  }
  // Move the cache entry back under the pre-reload base (the reload driver
  // re-keyed it to the failed base). The entry carries the namespace's
  // cache-owned reference; the frame's own reference is released by the
  // unwinding pop right after this rollback returns.
  auto cacheIter = moduleCache_.find(newBaseIdx);
  Slot nsSlot;
  if (cacheIter != moduleCache_.end()) {
    nsSlot = cacheIter->second;
  } else {
    nsSlot = Slot::MakeObject(nsObj);
    GcRef(reinterpret_cast<GcHeader *>(nsObj));
  }
  moduleCache_.erase(newBaseIdx);
  moduleCache_[oldBaseIdx] = nsSlot;
  reloadSnapshots_.erase(nsObj);
  reloadOldBaseByNs_.erase(nsObj);
  if (movedIter != reloadMovedPathKeys_.end()) {
    reloadMovedPathKeys_.erase(nsObj);
  }
  LOG_D << "reload: rolled back module '" << moduleName << "' to the previous revision";
}

// Retire one module body frame (import or reload): hand the namespace to the
// caller as the frame's single result slot, re-home body globals into the
// namespace attrs, release the bookkeeping, and pop the frame. The three
// former copies of this logic (slice executor, both eval loops) are merged
// here so the reload finalize step and the block-scoped-slot skip cannot
// drift apart again.
void VM::RetireModuleFrame() {
  Frame *frame = E().frame_;
  Slot namespaceSlot = Slot::MakeObject(frame->moduleObject);
  GcUnref(reinterpret_cast<GcHeader *>(frame->moduleObject));
  // Cache module namespace to avoid re-execution on subsequent imports
  if (frame->cacheModule) {
    GcRef(reinterpret_cast<GcHeader *>(frame->moduleObject));
    moduleCache_[frame->code] = namespaceSlot;
  }
  if (E().frameDepth_ >= 2) {
    E().frameStack_[E().frameDepth_ - 2].slots.EmplaceBack(std::move(namespaceSlot));
  }
  // Re-home the module frame's globals into the namespace object's attrs.
  // The module body runs with its globals (import bindings included) in
  // frame-local storage, but the module's methods and closures outlive the
  // frame and resolve those globals through the namespace attrs - without
  // this sync the bindings die with the frame's reuse and every later
  // reader either fails or captures stale state. Same keying as
  // InstStoreGlobal's attrs store. Fill-if-absent: a function frame's
  // StoreGlobal during the body wrote the attrs only (the store deliberately
  // skips the caller's vars), so the frame slot for that symbol still holds
  // the body's initial value. Every module-body store mirrors into the attrs
  // (InstStoreLocal's SyncModuleAttr), which makes the attrs entry the newer
  // of the two whenever both exist - an unconditional Insert here would
  // resurrect the stale frame value over a live function-frame write (an
  // import-time registry built through extern-writing helpers read back
  // empty cross-module).
  {
    const auto &modCode = codes_[frame->code];
    auto *nsObj = frame->moduleObject;
    const size_t symCount = modCode.symbols.size();
    auto &vars = frame->vars;
    for (size_t vi = 0; vi < vars.size() && vi < symCount; ++vi) {
      // Block-scoped slots (loop elements, block-owned bindings) stay
      // frame-local: their binding died at block exit, and back-filling the
      // namespace would expose the last block value through dynamic lookup.
      if (modCode.blockScopedSyms.count(static_cast<ssize_t>(vi)) > 0) {
        continue;
      }
      const Slot &v = vars[vi];
      if (v.Type() == SlotInvalid || v.Type() == SlotVoid) {
        continue;
      }
      const uint32_t nameId = SymInternId(frame->code, static_cast<ssize_t>(vi));
      if (nsObj->attrs.Find(nameId) == nullptr) {
        nsObj->attrs.Insert(nameId, v);
      }
    }
  }
  // One in-flight body retires (initializer imports included - the cache
  // write above is conditional, but a parked plain import must re-run either
  // way).
  RetireModuleInit(frame->code);
  if (frame->reloadPreserveState) {
    FinishReloadBody(frame);
  }
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(frame);
  }
  PopFrame();
}

}  // namespace vm
}  // namespace lang
