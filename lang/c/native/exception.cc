#include "exception.h"
#include "native_class.h"
#include "vm/slot.h"
#include "vm/exceptions.h"
#include "vm/gc.h"

#include <functional>
#include <string>
#include <vector>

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

// Factory for one built-in exception subclass: identical shape to the root
// constructor, carrying the subclass name so typed catch filters (SPEC
// 18.1.5, MRO via the same hierarchy table) and type(e).name report it.
NativeClassFactory MakeTypedExceptionFactory(std::string className) {
  return [className = std::move(className)](const std::vector<Slot> &args, const std::string &filename, int lineno,
                                            int colStart, int colLen) -> Slot {
    std::string msg = className;
    if (!args.empty() && args[0].Type() == SlotString) {
      msg = args[0].GetString()->data;
    }
    auto *info = GcNew<ExceptionInfo>();
    info->filename = filename;
    info->message = std::move(msg);
    info->className = className;
    info->lineno = lineno;
    info->colStart = colStart;
    info->colLen = colLen;
    return Slot::Exception(info);
  };
}

}  // namespace

void RegisterException() {
  NativeClassRegistry::Instance().Register({"Exception", {"message"}, &CreateException});
  // Every built-in subclass of the exception hierarchy is user-constructible
  // with the same constructor shape as the root. The class list derives from
  // the single hierarchy table in vm.h that catch matching uses, so
  // constructible types and catchable types stay in sync by construction.
  for (const auto &name : vm::ExceptionClassNames()) {
    if (name == "Exception") {
      continue;
    }
    NativeClassRegistry::Instance().Register({name, {"message"}, MakeTypedExceptionFactory(name)});
  }
}

}  // namespace native
}  // namespace lang
