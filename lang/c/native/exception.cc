#include "exception.h"
#include "native_class.h"
#include "vm/vm.h"

namespace lang {
namespace native {

namespace {

using vm::Slot;
using vm::ExceptionInfo;
using vm::SlotString;
using vm::GcNew;

Slot CreateException(const std::vector<Slot>& args,
                     const std::string& filename,
                     int lineno,
                     int colStart,
                     int colLen) {
    std::string msg = "exception";
    if (!args.empty() && args[0].type == SlotString) {
        msg = args[0].value.gcStr->data;
    }
    auto* info = GcNew<ExceptionInfo>();
    info->filename = filename;
    info->message = std::move(msg);
    info->lineno = lineno;
    info->colStart = colStart;
    info->colLen = colLen;
    return Slot::WrapException(info);
}

}  // namespace

void RegisterException() {
    NativeClassRegistry::Instance().Register(
        {"Exception", {"message"}, &CreateException});
}

}  // namespace native
}  // namespace lang
