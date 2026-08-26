#include "exception.h"
#include "native_class.h"
#include "vm/vm.h"

namespace lang {
namespace native {

namespace {

using vm::ExceptionInfo;
using vm::GcNew;
using vm::Slot;
using vm::SlotString;

Slot CreateException(const std::vector<Slot> &args, const std::string &filename, int lineno, int colStart, int colLen) {
  std::string msg = "exception";
  if (!args.empty() && args[0].Type() == SlotString) {
    msg = args[0].GetString()->data;
  }
  auto *info = GcNew<ExceptionInfo>();
  info->filename = filename;
  info->message = std::move(msg);
  info->className = "Exception";
  info->lineno = lineno;
  info->colStart = colStart;
  info->colLen = colLen;
  return Slot::Exception(info);
}

}  // namespace

void RegisterException() { NativeClassRegistry::Instance().Register({"Exception", {"message"}, &CreateException}); }

}  // namespace native
}  // namespace lang
