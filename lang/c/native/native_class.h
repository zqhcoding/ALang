#pragma once
#include <functional>
#include <string>
#include <vector>
#include <unordered_set>

namespace lang {
namespace vm {
struct Slot;
class VM;
}

namespace native {

using NativeClassFactory = std::function<vm::Slot(const std::vector<vm::Slot>& args,
                                                   const std::string& filename,
                                                   int lineno,
                                                   int colStart,
                                                   int colLen)>;

struct NativeClassDef {
    std::string name;
    std::vector<std::string> attrNames;
    NativeClassFactory factory;
};

class NativeClassRegistry {
public:
    static NativeClassRegistry& Instance();
    void Register(const NativeClassDef& def);
    void SetFactory(const std::string& name, NativeClassFactory factory);
    void SetAttrNames(const std::string& name, const std::vector<std::string>& attrNames);
    bool IsNative(const std::string& name) const;
    const NativeClassDef* Find(const std::string& name) const;
    const std::vector<NativeClassDef>& All() const;
    void Clear();

private:
    NativeClassRegistry() = default;
    std::vector<NativeClassDef> defs_;
    std::unordered_set<std::string> names_;
};

// Register all native class handlers with a VM instance.
// Called by VM constructors.
void RegisterNativeClassHandlers(vm::VM& vm);

}  // namespace native
}  // namespace lang
