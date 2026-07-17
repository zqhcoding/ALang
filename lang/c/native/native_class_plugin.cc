#include "native_class_plugin.h"
#include "native_class.h"
#include "api/lang_native_class.h"
#include "vm/vm.h"
#include "vm/gc.h"

#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace lang {
namespace native {

// ========== Lazy-loading native class plugin support ==========

// Global map: class name -> shared_ptr<NativeClassFactory> for lazy factory update.
static std::unordered_map<std::string, std::shared_ptr<NativeClassFactory>> gLazyFactories;

// --- API implementations exposed to .so plugins ---

static void* NewObjectImpl() {
  return static_cast<void*>(vm::GcNew<vm::Object>());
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
      auto* gs = vm::GcNew<vm::GcString>(val.value.strVal ? val.value.strVal : "");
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
  NativeClassRegistry::Instance().SetAttrNames(name, names);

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
          cArgs[i].value.strVal = args[i].value.gcStr->c_str();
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
    auto* def = NativeClassRegistry::Instance().Find(nameStr);
    int attrCnt = def ? static_cast<int>(def->attrNames.size()) : 0;

    // Prepare output array.
    std::vector<LangNcValue> outAttrs(attrCnt);
    cFactory(cArgs.data(), static_cast<int>(cArgs.size()), outAttrs.data(), attrCnt);

    // Create Object and set attrs.
    auto* obj = vm::GcNew<vm::Object>();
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
void InitNativeClassPlugins(const std::string& dir) {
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

}  // namespace native
}  // namespace lang
