#include "native_class.h"

namespace lang {
namespace native {

NativeClassRegistry& NativeClassRegistry::Instance() {
    static NativeClassRegistry instance;
    return instance;
}

void NativeClassRegistry::Register(const NativeClassDef& def) {
    if (names_.count(def.name)) return;
    defs_.push_back(def);
    names_.insert(def.name);
}

void NativeClassRegistry::SetFactory(const std::string& name, NativeClassFactory factory) {
    for (auto& d : defs_) {
        if (d.name == name) {
            d.factory = std::move(factory);
            return;
        }
    }
}

void NativeClassRegistry::SetAttrNames(const std::string& name,
                                        const std::vector<std::string>& attrNames) {
    for (auto& d : defs_) {
        if (d.name == name) {
            d.attrNames = attrNames;
            return;
        }
    }
}

bool NativeClassRegistry::IsNative(const std::string& name) const {
    return names_.count(name) > 0;
}

const NativeClassDef* NativeClassRegistry::Find(const std::string& name) const {
    for (const auto& d : defs_) {
        if (d.name == name) return &d;
    }
    return nullptr;
}

const std::vector<NativeClassDef>& NativeClassRegistry::All() const {
    return defs_;
}

void NativeClassRegistry::Clear() {
    defs_.clear();
    names_.clear();
}

}  // namespace native
}  // namespace lang
