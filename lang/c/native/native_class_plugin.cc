#include "native_class_plugin.h"
#include "native_class.h"
#include "api/lang_native_class.h"
#include "vm/vm.h"
#include "vm/gc.h"
#include "win_module_loader.h"

#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
// windows.h is included AFTER vm.h (and slot.h) in this unit, so the
// top-of-slot.h guard has already run when wingdi defines GetObjectA/W -
// the macro is live again here and would silently rename the
// Slot::GetObject accessor below. Undefine it once more after the include
// block; the slot.h guard stays for the include orders it does cover.
#if defined(GetObject)
#undef GetObject
#endif
#endif

namespace fs = std::filesystem;

namespace lang {
namespace native {

// ========== Lazy-loading native class plugin support ==========

// Global map: class name -> shared_ptr<NativeClassFactory> for lazy factory update.
static std::unordered_map<std::string, std::shared_ptr<NativeClassFactory>> gLazyFactories;

// --- API implementations exposed to .so plugins ---

static void *NewObjectImpl() { return static_cast<void *>(vm::GcNew<vm::Object>()); }

static void SetAttrImpl(void *objPtr, const char *name, LangNcValue val) {
  auto *obj = static_cast<vm::Object *>(objPtr);
  vm::Slot slot;
  switch (val.type) {
    case LANG_NC_INT:
      slot = vm::Slot::Int(val.value.intVal);
      break;
    case LANG_NC_FLOAT:
      slot = vm::Slot::Float(val.value.floatVal);
      break;
    case LANG_NC_BOOL:
      slot = vm::Slot::Bool(val.value.boolVal != 0);
      break;
    case LANG_NC_STRING: {
      auto *gs = vm::GcNew<vm::GcString>(val.value.strVal ? val.value.strVal : "");
      slot = vm::Slot::String(gs);
      break;
    }
    case LANG_NC_OBJECT:
      slot = vm::Slot::MakeObject(static_cast<vm::Object *>(val.value.objVal));
      break;
    default:
      slot = vm::Slot::Void();
      break;
  }
  auto *vm = vm::GcCollector::instance().vm();
  obj->attrs.Insert(vm->InternName(name), slot);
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

static LangNcValue MakeStringImpl(const char *str) {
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

static LangNcValue MakeObjectResultImpl(void *obj) {
  LangNcValue v;
  v.type = LANG_NC_OBJECT;
  v.value.objVal = obj;
  return v;
}

// RegisterFactoryImpl: called by .so's LangNativeClassInit to register the real factory.
static int RegisterFactoryImpl(const char *name, LangNcFactory cFactory, const char **attrNames, int attrCount) {
  auto it = gLazyFactories.find(name);
  if (it == gLazyFactories.end()) {
    return -1;
  }

  // Update registry with real attr names.
  std::vector<std::string> names;
  for (int i = 0; i < attrCount; i++) {
    names.emplace_back(attrNames[i]);
  }
  NativeClassRegistry::Instance().SetAttrNames(name, names);

  // Wrap C factory in NativeClassFactory.
  *it->second = [cFactory, nameStr = std::string(name)](const std::vector<vm::Slot> &args, const std::string &filename,
                                                        int lineno, int colStart, int colLen) -> vm::Slot {
    // GcGuard prevents GC during factory execution: GcNew<Object> creates an
    // unrooted C++ local, and subsequent SetAttrImpl calls allocate GcStrings
    // that could trigger a sweep, freeing the unrooted object.
    vm::GcGuard gcGuard;

    // Convert args to LangNcValue.
    std::vector<LangNcValue> cArgs(args.size());
    for (size_t i = 0; i < args.size(); i++) {
      switch (args[i].Type()) {
        case vm::SlotInt:
          cArgs[i].type = LANG_NC_INT;
          cArgs[i].value.intVal = args[i].GetInt();
          break;
        case vm::SlotFloat:
          cArgs[i].type = LANG_NC_FLOAT;
          cArgs[i].value.floatVal = args[i].GetFloat();
          break;
        case vm::SlotBool:
          cArgs[i].type = LANG_NC_BOOL;
          cArgs[i].value.boolVal = args[i].GetBool();
          break;
        case vm::SlotString:
          cArgs[i].type = LANG_NC_STRING;
          cArgs[i].value.strVal = args[i].GetString()->c_str();
          break;
        case vm::SlotObject:
          cArgs[i].type = LANG_NC_OBJECT;
          cArgs[i].value.objVal = args[i].GetObject();
          break;
        default:
          cArgs[i].type = LANG_NC_VOID;
          break;
      }
    }

    // Get attr count from registry.
    auto *def = NativeClassRegistry::Instance().Find(nameStr);
    int attrCnt = def ? static_cast<int>(def->attrNames.size()) : 0;

    // Prepare output array.
    std::vector<LangNcValue> outAttrs(attrCnt);
    cFactory(cArgs.data(), static_cast<int>(cArgs.size()), outAttrs.data(), attrCnt);

    // Create Object and set attrs.
    auto *obj = vm::GcNew<vm::Object>();
    obj->className = nameStr;
    obj->classCodeIndex = 0;
    if (def) {
      for (int i = 0; i < attrCnt && i < static_cast<int>(def->attrNames.size()); i++) {
        SetAttrImpl(obj, def->attrNames[i].c_str(), outAttrs[i]);
      }
    }

    return vm::Slot::MakeObject(obj);
  };

  return 0;
}

// Global API struct for .so plugins (permanent lifetime).
static const LangNcApi kLangNcApi = {
  LANG_NC_API_VERSION, &RegisterFactoryImpl, &NewObjectImpl, &SetAttrImpl,    &MakeObjectResultImpl,
  &MakeIntImpl,        &MakeFloatImpl,       &MakeBoolImpl,  &MakeStringImpl, &MakeVoidImpl,
};

// Step 1: scan directory for native class .so files and register skeletons.
void InitNativeClassPlugins(const std::string &dir) {
  if (!fs::is_directory(dir)) {
    std::cerr << "warning: AL_NATIVE_CLASS_PATH is not a directory: " << dir << std::endl;
    return;
  }

  // Find plugin .so/.dylib/.dll files in the directory (only top-level, no recursion).
#ifdef _WIN32
  static constexpr const char kPluginExt[] = ".dll";
#else
  static constexpr const char kPluginExt[] = ".so";
#endif
  try {
    for (const auto &entry : fs::directory_iterator(dir)) {
      auto path = entry.path();
      if (path.extension() != kPluginExt) {
        continue;
      }

      std::string stem = path.stem().string();
      if (stem.empty()) {
        continue;
      }

      // Format: <ClassName>_<AttrCount>
      // e.g., Counter_1.so, Point_2.so, mynet_http_Post_3.so
      auto usPos = stem.rfind('_');
      if (usPos == std::string::npos || usPos == 0) {
        continue;
      }

      std::string countStr = stem.substr(usPos + 1);
      char *end = nullptr;
      long attrCount = std::strtol(countStr.c_str(), &end, 10);
      if (*end != '\0' || attrCount < 0) {
        std::cerr << "warning: invalid native class filename (expected <Name>_<N>.so): " << path.filename().string()
                  << std::endl;
        continue;
      }

      std::string className = stem.substr(0, usPos);

      // Check for duplicate class names.
      if (NativeClassRegistry::Instance().IsNative(className)) {
        continue;
      }

      // Create placeholder attr names (correct count for compiler).
      std::vector<std::string> placeholderAttrs(static_cast<size_t>(attrCount));
      for (int i = 0; i < attrCount; i++) {
        placeholderAttrs[static_cast<size_t>(i)] = "param" + std::to_string(i);
      }

      // Create shared_ptr for lazy factory update.
      auto realFactory = std::make_shared<NativeClassFactory>();
      gLazyFactories[className] = realFactory;

      std::string soPath = entry.path().string();

      // Register skeleton with lazy-loading lambda.
      NativeClassRegistry::Instance().Register({
        className,
        placeholderAttrs,
        [realFactory, soPath, className](const std::vector<vm::Slot> &args, const std::string &filename, int lineno,
                                         int colStart, int colLen) -> vm::Slot {
          if (!*realFactory) {
#ifdef _WIN32
            ModuleLoadResult loadResult = LoadModuleWithDeps(soPath);
            if (!loadResult.handle) {
              throw std::runtime_error(FormatModuleLoadError(className, soPath, loadResult));
            }
            void *handle = loadResult.handle;
            auto initFn = reinterpret_cast<int (*)(const LangNcApi *)>(
              GetProcAddress(static_cast<HMODULE>(handle), "LangNativeClassInit"));
            if (!initFn) {
              FreeLibrary(static_cast<HMODULE>(handle));
              throw std::runtime_error("Missing LangNativeClassInit in " + soPath);
            }
#else
            void *handle = dlopen(soPath.c_str(), RTLD_NOW | RTLD_GLOBAL);
            if (!handle) {
              throw std::runtime_error(std::string("Failed to load native class plugin: ") + dlerror());
            }
            auto initFn = reinterpret_cast<int (*)(const LangNcApi *)>(dlsym(handle, "LangNativeClassInit"));
            if (!initFn) {
              dlclose(handle);
              throw std::runtime_error("Missing LangNativeClassInit in " + soPath);
            }
#endif
            int result = initFn(&kLangNcApi);
            if (result != 0) {
              throw std::runtime_error("LangNativeClassInit failed for " + soPath);
            }
            if (!*realFactory) {
              throw std::runtime_error("LangNativeClassInit did not register factory for " + soPath);
            }
          }
          return (*realFactory)(args, filename, lineno, colStart, colLen);
        },
      });
    }
  } catch (const std::exception &e) {
    std::cerr << "warning: failed to scan native class plugins: " << e.what() << std::endl;
  }
}

// ========== End of native class plugin support ==========

}  // namespace native
}  // namespace lang
