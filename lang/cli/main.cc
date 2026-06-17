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

#include "common/common.h"
#include "compiler/compiler.h"
#include "compiler/cache/bytecode_cache.h"
#include "compiler/cache/bundle_cache.h"
#include "emit/c_emitter.h"
#include "lexer/lexer.h"
#include "options.h"
#include "parser/parser.h"
#include "parser/module_loader.h"
#include "vm/vm.h"
#include "native/native_class.h"
#include "api/lang_native_class.h"

#include <chrono>
#include <filesystem>
#include <dlfcn.h>
#include <cstring>
namespace fs = std::filesystem;

using namespace lang;

// Loaded modules result for standalone .alc/.alb execution
struct LoadedModules {
  std::vector<compiler::Code> mainCodes;
  std::string mainSourcePath;
  std::string mainModuleName;
  std::unordered_map<std::string, std::vector<compiler::Code>> moduleCodesMap;
  std::vector<std::unique_ptr<compiler::BytecodeCache>> cachePool;
};

// Load .alc file with transitive BFS walk via dependency list
LoadedModules LoadAlcWithDependencies(const std::string &alcPath, const struct arguments &args) {
  LoadedModules result;
  auto mainAlcCache = std::make_unique<compiler::BytecodeCache>();
  compiler::CachedHeader alcHeader;
  if (!mainAlcCache->IsValid(alcPath, "", true) || !mainAlcCache->Load(alcPath, result.mainCodes, alcHeader)) {
    std::cerr << "error: failed to load .alc file: " << alcPath << std::endl;
    exit(EXIT_FAILURE);
  }
  result.mainSourcePath = alcHeader.sourcePath;
  result.mainModuleName = alcHeader.moduleName;
  result.cachePool.push_back(std::move(mainAlcCache));

  // Dump main module if requested
  if (args.compile && !args.silent) {
    compiler::BytecodeCache::Dump(result.mainCodes, alcHeader.moduleName);
  }

  // BFS walk: load transitive module .alc caches via dependency list
  std::unordered_set<std::string> loadedModules;
  loadedModules.insert(alcHeader.moduleName);
  std::vector<std::string> loadQueue = alcHeader.dependencies;

  parser::ModuleLoader alcModuleLoader;
  while (!loadQueue.empty()) {
    std::string modName = loadQueue.back();
    loadQueue.pop_back();
    if (loadedModules.count(modName)) {
      continue;
    }
    loadedModules.insert(modName);

    // Find module .alc file: search relative to main .alc, then import paths
    std::string modAlcPath;
    auto modAlPath = alcModuleLoader.FindAlModuleFile(modName, alcHeader.sourcePath);
    if (!modAlPath.empty()) {
      // Derive .alc path from .al source path (standard cache structure)
      compiler::BytecodeCache pathCache;
      modAlcPath = pathCache.GetCachePath(modName, modAlPath);
    } else {
      // Try direct .alc search alongside main .alc
      modAlcPath = alcModuleLoader.FindAlcModuleFile(modName, alcPath);
    }

    auto modCache = std::make_unique<compiler::BytecodeCache>();
    std::vector<compiler::Code> modCodes;
    compiler::CachedHeader modHeader;
    if (!modAlcPath.empty() && modCache->IsValid(modAlcPath, "", true) &&
        modCache->Load(modAlcPath, modCodes, modHeader)) {
      result.moduleCodesMap[modName] = modCodes;
      result.cachePool.push_back(std::move(modCache));
      for (const auto &dep : modHeader.dependencies) {
        if (!loadedModules.count(dep)) {
          loadQueue.push_back(dep);
        }
      }

      // Dump if requested
      if (args.compile && !args.silent) {
        compiler::BytecodeCache::Dump(modCodes, modName);
      }
    } else {
      std::cerr << "warning: module '" << modName << "' .alc not found" << std::endl;
    }
  }

  return result;
}

// Load bundle manifest with all module .alc files
LoadedModules LoadBundleModules(const std::string &bundleDir, const struct arguments &args) {
  LoadedModules result;
  compiler::BundleCache bundleCache;
  compiler::BundleManifest manifest;
  std::string manifestPath = bundleDir + "/manifest.alb";

  if (!bundleCache.LoadManifest(manifestPath, manifest)) {
    std::cerr << "error: failed to load bundle manifest: " << manifestPath << std::endl;
    exit(EXIT_FAILURE);
  }
  result.mainModuleName = manifest.mainModule;

  // Find main module .alc in bundle
  std::string mainAlcPath;
  for (const auto &entry : manifest.modules) {
    if (entry.moduleName == manifest.mainModule) {
      mainAlcPath = bundleDir + "/" + entry.alcRelativePath;
      break;
    }
  }
  if (mainAlcPath.empty()) {
    std::cerr << "error: main module '" << manifest.mainModule << "' not found in manifest" << std::endl;
    exit(EXIT_FAILURE);
  }

  // Load main module .alc
  auto mainAlcCache = std::make_unique<compiler::BytecodeCache>();
  compiler::CachedHeader mainHeader;
  if (!mainAlcCache->IsValid(mainAlcPath, "", true) || !mainAlcCache->Load(mainAlcPath, result.mainCodes, mainHeader)) {
    std::cerr << "error: failed to load main .alc from bundle: " << mainAlcPath << std::endl;
    exit(EXIT_FAILURE);
  }
  result.mainSourcePath = mainHeader.sourcePath;
  result.cachePool.push_back(std::move(mainAlcCache));

  // Dump main module if requested
  if (args.compile && !args.silent) {
    compiler::BytecodeCache::Dump(result.mainCodes, manifest.mainModule);
  }

  // Load all module .alc files from bundle
  for (const auto &entry : manifest.modules) {
    if (entry.moduleName == manifest.mainModule) {
      continue;
    }
    std::string alcPath = bundleDir + "/" + entry.alcRelativePath;

    auto modCache = std::make_unique<compiler::BytecodeCache>();
    std::vector<compiler::Code> modCodes;
    compiler::CachedHeader modHeader;
    if (modCache->IsValid(alcPath, "", true) && modCache->Load(alcPath, modCodes, modHeader)) {
      result.moduleCodesMap[entry.moduleName] = modCodes;
      result.cachePool.push_back(std::move(modCache));

      // Dump if requested
      if (args.compile && !args.silent) {
        compiler::BytecodeCache::Dump(modCodes, entry.moduleName);
      }
    } else {
      std::cerr << "warning: failed to load module '" << entry.moduleName << "' from bundle" << std::endl;
    }
  }

  return result;
}

// Execute loaded modules with VM
void ExecuteLoadedModules(const LoadedModules &loaded) {
  auto vm = vm::VM(loaded.mainCodes, loaded.mainSourcePath);
  vm.PreLoadModules(loaded.moduleCodesMap);
  vm.Run();
}

// Helper to convert duration to milliseconds
template <typename Duration>
double ToMs(const Duration &d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

// ========== Native class plugin support ==========

// Global map: class name -> shared_ptr<NativeClassFactory> for lazy factory update.
static std::unordered_map<std::string, std::shared_ptr<native::NativeClassFactory>> gLazyFactories;

// --- API implementations exposed to .so plugins ---

static void* NewObjectImpl() {
  return static_cast<void*>(lang::vm::GcNew<vm::Object>());
}

static void SetAttrImpl(void* objPtr, const char* name, LangNcValue val) {
  auto* obj = static_cast<vm::Object*>(objPtr);
  vm::Slot slot;
  switch (val.type) {
    case LANG_NC_INT:
      slot.type = vm::SlotInt;
      slot.value.int_ = val.value.intVal;
      break;
    case LANG_NC_FLOAT:
      slot.type = vm::SlotFloat;
      slot.value.float_ = val.value.floatVal;
      break;
    case LANG_NC_BOOL:
      slot.type = vm::SlotBool;
      slot.value.bool_ = val.value.boolVal != 0;
      break;
    case LANG_NC_STRING: {
      auto* gs = lang::vm::GcNew<vm::GcString>(val.value.strVal ? val.value.strVal : "");
      slot = vm::Slot::WrapString(gs);
      break;
    }
    case LANG_NC_OBJECT:
      slot = vm::Slot::WrapObject(static_cast<vm::Object*>(val.value.objVal));
      break;
    default:
      slot.type = vm::SlotVoid;
      break;
  }
  obj->attrs[name] = slot;
}

static LangNcValue MakeIntImpl(int64_t val) {
  LangNcValue v;
  v.type = LANG_NC_INT;
  v.value.intVal = val;
  return v;
}

static LangNcValue MakeFloatImpl(double val) {
  LangNcValue v;
  v.type = LANG_NC_FLOAT;
  v.value.floatVal = val;
  return v;
}

static LangNcValue MakeBoolImpl(int val) {
  LangNcValue v;
  v.type = LANG_NC_BOOL;
  v.value.boolVal = val;
  return v;
}

static LangNcValue MakeStringImpl(const char* str) {
  LangNcValue v;
  v.type = LANG_NC_STRING;
  v.value.strVal = str;
  return v;
}

static LangNcValue MakeVoidImpl() {
  LangNcValue v;
  v.type = LANG_NC_VOID;
  return v;
}

static LangNcValue MakeObjectResultImpl(void* obj) {
  LangNcValue v;
  v.type = LANG_NC_OBJECT;
  v.value.objVal = obj;
  return v;
}

// RegisterFactoryImpl: called by .so's LangNativeClassInit to register the real factory.
static int RegisterFactoryImpl(const char* name, LangNcFactory cFactory,
                                const char** attrNames, int attrCount) {
  auto it = gLazyFactories.find(name);
  if (it == gLazyFactories.end()) return -1;

  // Update registry with real attr names.
  std::vector<std::string> names;
  for (int i = 0; i < attrCount; i++) names.emplace_back(attrNames[i]);
  native::NativeClassRegistry::Instance().SetAttrNames(name, names);

    // Wrap C factory in NativeClassFactory.
    *it->second = [cFactory, nameStr = std::string(name)](
                    const std::vector<vm::Slot>& args,
                    const std::string& filename,
                    int lineno, int colStart, int colLen) -> vm::Slot {
    // Convert args to LangNcValue.
    std::vector<LangNcValue> cArgs(args.size());
    for (size_t i = 0; i < args.size(); i++) {
      switch (args[i].type) {
        case vm::SlotInt:
          cArgs[i].type = LANG_NC_INT;
          cArgs[i].value.intVal = args[i].value.int_;
          break;
        case vm::SlotFloat:
          cArgs[i].type = LANG_NC_FLOAT;
          cArgs[i].value.floatVal = args[i].value.float_;
          break;
        case vm::SlotBool:
          cArgs[i].type = LANG_NC_BOOL;
          cArgs[i].value.boolVal = args[i].value.bool_;
          break;
        case vm::SlotString:
          cArgs[i].type = LANG_NC_STRING;
          cArgs[i].value.strVal = args[i].value.str_;
          break;
        case vm::SlotObject:
          cArgs[i].type = LANG_NC_OBJECT;
          cArgs[i].value.objVal = args[i].value.addr;
          break;
        default:
          cArgs[i].type = LANG_NC_VOID;
          break;
      }
    }

    // Get attr count from registry.
    auto* def = native::NativeClassRegistry::Instance().Find(nameStr);
    int attrCnt = def ? static_cast<int>(def->attrNames.size()) : 0;

    // Prepare output array.
    std::vector<LangNcValue> outAttrs(attrCnt);
    cFactory(cArgs.data(), static_cast<int>(cArgs.size()), outAttrs.data(), attrCnt);

    // Create Object and set attrs.
    auto* obj = lang::vm::GcNew<vm::Object>();
    obj->className = nameStr;
    obj->classCodeIndex = 0;
    if (def) {
      for (int i = 0; i < attrCnt && i < static_cast<int>(def->attrNames.size()); i++) {
        SetAttrImpl(obj, def->attrNames[i].c_str(), outAttrs[i]);
      }
    }

    return vm::Slot::WrapObject(obj);
    };

  return 0;
}

// Global API struct for .so plugins (permanent lifetime).
static const LangNcApi kLangNcApi = {
    LANG_NC_API_VERSION,
    &RegisterFactoryImpl,
    &NewObjectImpl,
    &SetAttrImpl,
    &MakeObjectResultImpl,
    &MakeIntImpl,
    &MakeFloatImpl,
    &MakeBoolImpl,
    &MakeStringImpl,
    &MakeVoidImpl,
};

// Phase 1: Scan directory for native class .so files and register skeletons.
static void ScanNativeClassPlugins(const std::string& dir) {
  if (!fs::is_directory(dir)) {
    std::cerr << "warning: ALANG_NATIVE_CLASS_PATH is not a directory: " << dir << std::endl;
    return;
  }

  // Find plugin .so files in the directory (only top-level, no recursion).
  for (const auto& entry : fs::directory_iterator(dir)) {
    auto path = entry.path();
    if (path.extension() != ".so") continue;

    std::string stem = path.stem().string();
    if (stem.empty()) continue;

    // Format: <ClassName>_<AttrCount>
    // e.g., Counter_1.so, Point_2.so, mynet_http_Post_3.so
    auto usPos = stem.rfind('_');
    if (usPos == std::string::npos || usPos == 0) continue;

    std::string countStr = stem.substr(usPos + 1);
    char* end = nullptr;
    long attrCount = std::strtol(countStr.c_str(), &end, 10);
    if (*end != '\0' || attrCount < 0) {
      std::cerr << "warning: invalid native class filename (expected <Name>_<N>.so): "
                << path.filename().string() << std::endl;
      continue;
    }

    std::string className = stem.substr(0, usPos);

    // Check for duplicate class names.
    if (native::NativeClassRegistry::Instance().IsNative(className)) {
      continue;
    }

    // Create placeholder attr names (correct count for compiler).
    std::vector<std::string> placeholderAttrs(static_cast<size_t>(attrCount));
    for (int i = 0; i < attrCount; i++) {
      placeholderAttrs[static_cast<size_t>(i)] = "param" + std::to_string(i);
    }

    // Create shared_ptr for lazy factory update.
    auto realFactory = std::make_shared<native::NativeClassFactory>();
    gLazyFactories[className] = realFactory;

    std::string soPath = entry.path().string();

    // Register skeleton with lazy-loading lambda.
    native::NativeClassRegistry::Instance().Register({
        className,
        placeholderAttrs,
        [realFactory, soPath](const std::vector<vm::Slot>& args,
                               const std::string& filename,
                               int lineno, int colStart, int colLen) -> vm::Slot {
          if (!*realFactory) {
            void* handle = dlopen(soPath.c_str(), RTLD_NOW | RTLD_GLOBAL);
            if (!handle) {
              throw std::runtime_error(std::string("Failed to load native class plugin: ") +
                                        dlerror());
            }
            auto initFn = reinterpret_cast<int (*)(const LangNcApi*)>(
                dlsym(handle, "LangNativeClassInit"));
            if (!initFn) {
              dlclose(handle);
              throw std::runtime_error("Missing LangNativeClassInit in " + soPath);
            }
            int result = initFn(&kLangNcApi);
            if (result != 0) {
              throw std::runtime_error("LangNativeClassInit failed for " + soPath);
            }
            if (!*realFactory) {
              throw std::runtime_error(
                  "LangNativeClassInit did not register factory for " + soPath);
            }
          }
          return (*realFactory)(args, filename, lineno, colStart, colLen);
        },
    });
  }
}

// ========== End of native class plugin support ==========

/* Command-Line Interface */
int main(int argc, char **argv) {
  struct arguments args = GetOptions(argc, argv);

  LOG_OUT << "args: " << args.args[0] << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

  // Phase 1: Scan native class plugins (compiler-agnostic metadata).
  if (const char* nativeClassDir = std::getenv("ALANG_NATIVE_CLASS_PATH")) {
    ScanNativeClassPlugins(nativeClassDir);
  }

  // Determine input source: code string or file
  std::string filename;
  bool usingCodeString = (args.codeString != nullptr);
  if (usingCodeString) {
    filename = "<code-string>";
    StoreSource(filename, args.codeString);
  }

  // Timing instrumentation
  auto tStart = std::chrono::high_resolution_clock::now();
  auto tLexerStart = tStart;
  auto tLexerEnd = tStart;
  auto tParserStart = tStart;
  auto tParserEnd = tStart;
  auto tCompilerStart = tStart;
  auto tCompilerEnd = tStart;
  auto tVmStart = tStart;
  auto tVmEnd = tStart;
  auto tCacheStart = tStart;
  auto tCacheEnd = tStart;

  // Auto-detect: if --code not explicitly used, check if args[0] is a file
  bool isAlcFile = false;
  bool isAlbBundle = false;
  if (!usingCodeString) {
    const std::string arg0 = args.args[0];
    // Check for .alc bytecode cache file
    isAlcFile = (arg0.size() >= 4 && arg0.substr(arg0.size() - 4) == ".alc");
    if (args.fromCache && !isAlcFile) {
      // --from-cache forces .alc mode for any file
      isAlcFile = true;
    }
    // Check for .alb bundle directory
    if (!isAlcFile) {
      try {
        isAlbBundle = fs::is_directory(arg0) && fs::exists(fs::path(arg0) / "manifest.alb");
      } catch (...) {
        isAlbBundle = false;
      }
    }
    // If it ends with .al OR exists as a file, treat as source file
    bool isFile = (arg0.size() >= 3 && arg0.substr(arg0.size() - 3) == ".al");
    if (!isFile && !isAlcFile && !isAlbBundle) {
      try {
        isFile = fs::exists(arg0);
      } catch (...) {
        isFile = false;
      }
    }
    if (!isFile && !isAlcFile && !isAlbBundle) {
      // Treat as code string
      usingCodeString = true;
      args.codeString = args.args[0];
      filename = "<code-string>";
    }
  }

  // Resolve filename for file input
  if (!usingCodeString) {
    const std::string filenameArg = args.args[0];
    const auto path = fs::path(filenameArg);
    try {
      filename = fs::canonical(path).string();
    } catch (fs::filesystem_error &ex) {
      std::cout << "error: wrong path: " << path << std::endl;
      exit(EXIT_FAILURE);
    }
  }

  // Extract module name from filename (for cache)
  std::string mainModuleName;
  if (!usingCodeString) {
    mainModuleName = filename;
    size_t lastSlash = mainModuleName.find_last_of('/');
    if (lastSlash != std::string::npos) {
      mainModuleName = mainModuleName.substr(lastSlash + 1);
    }
    size_t lastDot = mainModuleName.find_last_of('.');
    if (lastDot != std::string::npos) {
      mainModuleName = mainModuleName.substr(0, lastDot);
    }
  }

  // --- Standalone .alc execution ---
  if (isAlcFile && args.interpret) {
    LoadedModules loaded = LoadAlcWithDependencies(filename, args);
    ExecuteLoadedModules(loaded);
    return 0;
  }

  // --- Bundle execution (.alb directory) ---
  if (isAlbBundle && args.interpret) {
    LoadedModules loaded = LoadBundleModules(filename, args);
    ExecuteLoadedModules(loaded);
    return 0;
  }

  // Bytecode caching variables
  std::vector<compiler::Code> cachedCodes;
  compiler::CachedHeader cachedHeader;
  bool useMainCache = false;
  compiler::BytecodeCache mainCache;
  std::string cachePath;

  if (!usingCodeString && args.bytecodeCache && args.interpret) {
    // Check cache BEFORE running lexer/parser/compiler
    cachePath = mainCache.GetCachePath(mainModuleName, filename);
    if (mainCache.IsValid(cachePath, filename)) {
      tCacheStart = std::chrono::high_resolution_clock::now();
      if (mainCache.Load(cachePath, cachedCodes, cachedHeader)) {
        useMainCache = true;
        tCacheEnd = std::chrono::high_resolution_clock::now();
        LOG_OUT << "Loaded main program from cache: " << cachePath;
      }
    }
  }

  lexer::Lexer *lexer = nullptr;
  parser::Parser *parser = nullptr;
  compiler::Compiler *compiler = nullptr;

  // Compile phases (skip if using cache)
  if (!useMainCache) {
    // Lexer phase
    tLexerStart = std::chrono::high_resolution_clock::now();
    if (usingCodeString) {
      lexer = new lexer::Lexer(args.codeString);
    } else {
      lexer = new lexer::Lexer(filename);
    }

    if (args.lex && !args.silent) {
      lexer->Dump();
    }
    tLexerEnd = std::chrono::high_resolution_clock::now();

    // Parser phase
    tParserStart = tLexerEnd;
    parser = new parser::Parser(lexer);
    parser->ParseCode();
    tParserEnd = std::chrono::high_resolution_clock::now();

    if (args.parse && !args.silent) {
      parser->DumpAst();
    }

    // C emit mode (requires parser, so check after parsing)
    if (args.emitC) {
      auto emitter = emit::CEmitter(parser);
      emitter.Emit();

      std::string cOutputFile;
      if (args.cOutput != nullptr) {
        cOutputFile = args.cOutput;
      } else if (args.compileC) {
        // Generate default output filename from input
        std::string inputFile = usingCodeString ? "code_string" : filename;
        size_t dotPos = inputFile.rfind('.');
        if (dotPos != std::string::npos) {
          cOutputFile = inputFile.substr(0, dotPos) + ".c";
        } else {
          cOutputFile = inputFile + ".c";
        }
      }

      if (args.cOutput != nullptr || args.compileC) {
        emitter.WriteToFile(cOutputFile);
        std::cout << "C code written to: " << cOutputFile << std::endl;
      } else {
        std::cout << emitter.GetCCode();
      }

      // Compile C code with gcc
      if (args.compileC) {
        std::string exeFile;
        size_t dotPos = cOutputFile.rfind('.');
        if (dotPos != std::string::npos) {
          exeFile = cOutputFile.substr(0, dotPos);
        } else {
          exeFile = cOutputFile + ".out";
        }

        // Find runtime library path (relative to executable or cwd)
        std::string runtimePath;
        if (!usingCodeString) {
          runtimePath = filename;
          size_t slashPos = runtimePath.rfind('/');
          if (slashPos != std::string::npos) {
            runtimePath = runtimePath.substr(0, slashPos);
          }
          slashPos = runtimePath.rfind('/');
          if (slashPos != std::string::npos) {
            runtimePath = runtimePath.substr(0, slashPos);
          }
          slashPos = runtimePath.rfind('/');
          if (slashPos != std::string::npos) {
            runtimePath = runtimePath.substr(0, slashPos);
          }
        } else {
          // For code string, use current working directory to find runtime
          runtimePath = fs::current_path().string();
        }
        std::string runtimeHeader = runtimePath + "/lang/c/emit/c_runtime.h";
        std::string runtimeLib = runtimePath + "/build/lang/c/emit/libc_runtime.a";

        std::string gccCmd = "gcc -o " + exeFile + " " + cOutputFile + " -I" + runtimePath + "/lang/c/emit";
        if (fs::exists(runtimeLib)) {
          gccCmd += " " + runtimeLib;
        }

        std::cout << "Compiling: " << gccCmd << std::endl;
        int ret = system(gccCmd.c_str());
        if (ret == 0) {
          std::cout << "Compiled successfully: " << exeFile << std::endl;

          // Run the compiled executable
          if (args.runC) {
            std::cout << "Running: " << exeFile << std::endl;
            std::cout << "--- Output ---" << std::endl;
            ret = system(exeFile.c_str());
            std::cout << "--- End ---" << std::endl;
          }
        } else {
          std::cerr << "Compilation failed with code: " << ret << std::endl;
          return EXIT_FAILURE;
        }
      }

      // Clean up and exit for C emit mode
      delete lexer;
      delete parser;
      return EXIT_SUCCESS;
    }

    // Compiler phase
    tCompilerStart = tParserEnd;
    compiler::Compiler::SetBytecodeCacheEnabled(args.bytecodeCache);
    compiler = new compiler::Compiler(parser);
    compiler->Compile();
    tCompilerEnd = std::chrono::high_resolution_clock::now();

    if (args.compile && !args.silent) {
      compiler->Dump();
    }

    // Save to cache (if not using cache, create new cache)
    if (!usingCodeString && args.bytecodeCache && compiler != nullptr) {
      std::string saveCachePath = mainCache.GetCachePath(mainModuleName, filename);
      mainCache.Save(saveCachePath, compiler->codes(), mainModuleName, filename);
      LOG_OUT << "Saved main program to cache: " << saveCachePath;
    }
  } else {
    // Using cache - dump cached bytecode if requested
    if (args.compile && !args.silent) {
      compiler::BytecodeCache::Dump(cachedCodes, cachedHeader.moduleName);

      // Dump transitive module caches via BFS walk using dependency list
      std::unordered_set<std::string> dumpedModules;
      dumpedModules.insert(cachedHeader.moduleName);
      std::vector<std::string> dumpQueue = cachedHeader.dependencies;

      parser::ModuleLoader moduleLoader;
      while (!dumpQueue.empty()) {
        std::string modName = dumpQueue.back();
        dumpQueue.pop_back();
        if (dumpedModules.count(modName)) {
          continue;
        }
        dumpedModules.insert(modName);

        compiler::BytecodeCache modCache;
        std::vector<compiler::Code> modCodes;
        compiler::CachedHeader modHeader;
        // Find the .al source file to derive the .alc cache path
        auto modAlPath = moduleLoader.FindAlModuleFile(modName, cachedHeader.sourcePath);
        if (modAlPath.empty()) {
          continue;
        }
        std::string modCachePath = modCache.GetCachePath(modName, modAlPath);
        if (modCache.IsValid(modCachePath, modAlPath) && modCache.Load(modCachePath, modCodes, modHeader)) {
          compiler::BytecodeCache::Dump(modCodes, modName);
          // Add this module's dependencies to the queue
          for (const auto &dep : modHeader.dependencies) {
            if (!dumpedModules.count(dep)) {
              dumpQueue.push_back(dep);
            }
          }
        }
      }
    }
  }

  // --- Bundle creation (--bundle) ---
  if (args.createBundle && compiler != nullptr) {
    std::string bundleDir = args.bundleOutput ? args.bundleOutput : (mainModuleName + ".alb");
    fs::create_directories(bundleDir);

    // Save main module as standalone .alc (no source dependency)
    compiler::BytecodeCache mainAlcCache;
    std::string mainAlcPath = std::string(bundleDir) + "/main.alc";
    mainAlcCache.SaveStandalone(mainAlcPath, compiler->codes(), mainModuleName);

    // Collect all transitive module codes
    auto allModuleCodes = compiler->CollectTransitiveModuleCodes();

    // Build manifest module entries
    compiler::BundleManifest manifest;
    manifest.mainModule = mainModuleName;
    compiler::BundleModuleEntry mainEntry;
    mainEntry.moduleName = mainModuleName;
    mainEntry.alcRelativePath = "main.alc";
    mainEntry.dependencies = compiler::BytecodeCache::ExtractDependencies(compiler->codes());
    manifest.modules.push_back(mainEntry);

    // Save each imported module as standalone .alc (preserving path hierarchy)
    for (const auto &[modName, modCodes] : allModuleCodes) {
      // Convert module name to file path: "subpkg/helper" → "subpkg/helper.alc"
      std::string alcRelPath = modName + ".alc";
      std::string alcFullPath = std::string(bundleDir) + "/" + alcRelPath;

      // Create subdirectories for hierarchical module names
      fs::path alcDir = fs::path(alcFullPath).parent_path();
      if (!alcDir.empty()) {
        fs::create_directories(alcDir);
      }

      compiler::BytecodeCache modAlcCache;
      modAlcCache.SaveStandalone(alcFullPath, modCodes, modName);

      compiler::BundleModuleEntry entry;
      entry.moduleName = modName;
      entry.alcRelativePath = alcRelPath;
      entry.dependencies = compiler::BytecodeCache::ExtractDependencies(modCodes);
      manifest.modules.push_back(entry);
    }

    // Write manifest
    compiler::BundleCache bundleCache;
    std::string manifestPath = std::string(bundleDir) + "/manifest.alb";
    bundleCache.SaveManifest(manifestPath, manifest);

    std::cout << "Bundle created: " << bundleDir << " (" << manifest.modules.size() << " modules)" << std::endl;

    // Clean up and exit
    delete lexer;
    delete parser;
    delete compiler;
    return EXIT_SUCCESS;
  }

  // VM execution
  if (args.interpret) {
    tVmStart = tCompilerEnd;
    auto tVmConstructStart = tVmStart;

    // Use cachedCodes or compiler codes
    const std::vector<compiler::Code> &codesToRun = useMainCache ? cachedCodes : compiler->codes();

    // Pass correct filename to VM
    std::string vmFilename = useMainCache ? cachedHeader.sourcePath : filename;
    auto vm = vm::VM(codesToRun, vmFilename);
    if (!useMainCache && compiler != nullptr) {
      vm.PreLoadModules(compiler->moduleCodesMap());
    }
    auto tVmConstructEnd = std::chrono::high_resolution_clock::now();
    vm.Run();
    auto tVmRunEnd = std::chrono::high_resolution_clock::now();
    tVmEnd = tVmRunEnd;

    // Print detailed timing if requested
    if (args.timing) {
      auto tEnd = tVmEnd;
      double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
      double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
      double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
      double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
      double vmConstructMs = ToMs(tVmConstructEnd - tVmConstructStart);
      double vmRunMs = ToMs(tVmRunEnd - tVmConstructEnd);
      double vmTotalMs = ToMs(tVmEnd - tVmStart);
      double totalMs = ToMs(tEnd - tStart);
      double startupMs = ToMs(tLexerStart - tStart);

      std::cout << "\n=== Phase Timing Report ===\n";
      std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
      if (useMainCache) {
        std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
      } else {
        std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
        std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
        std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
      }
      std::cout << "VM Construct: " << vmConstructMs << " ms (" << (vmConstructMs / totalMs * 100) << "%)\n";
      std::cout << "VM Run:       " << vmRunMs << " ms (" << (vmRunMs / totalMs * 100) << "%)\n";
      std::cout << "VM Total:     " << vmTotalMs << " ms (" << (vmTotalMs / totalMs * 100) << "%)\n";
      std::cout << "Total:    " << totalMs << " ms\n";
      std::cout << "===========================\n";
    }
  } else if (args.timing) {
    // Print timing for non-interpret mode
    auto tEnd = tCompilerEnd;
    double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
    double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
    double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
    double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
    double totalMs = ToMs(tEnd - tStart);
    double startupMs = ToMs(tLexerStart - tStart);

    std::cout << "\n=== Phase Timing Report ===\n";
    std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
    if (useMainCache) {
      std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
    } else {
      std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
      std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
      std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
    }
    std::cout << "Total:    " << totalMs << " ms\n";
    std::cout << "===========================\n";
  }

  // Clean up
  if (lexer != nullptr) {
    delete lexer;
  }
  if (parser != nullptr) {
    delete parser;
  }
  if (compiler != nullptr) {
    delete compiler;
  }
  return 0;
}