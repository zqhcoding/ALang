#ifndef __VM_CORE_IO_INTERNAL_H__
#define __VM_CORE_IO_INTERNAL_H__

// Shared seam for the io modules (core/io/) and the lifecycle paths that
// still live in vm.cc.

#include "vm/vm.h"

namespace lang {
namespace vm {

// Register the VM whose event loop owns the console-resize sweep (Windows
// console records only; the registry lives in stdio.cc).
void SetResizeSweepVm(VM *vm);

}  // namespace vm
}  // namespace lang
#endif  // __VM_CORE_IO_INTERNAL_H__
