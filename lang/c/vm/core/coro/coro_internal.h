#ifndef __VM_CORE_CORO_INTERNAL_H__
#define __VM_CORE_CORO_INTERNAL_H__

// Shared helpers for the coroutine runtime modules (core/coro/, core/mn/)
// and the slice/dispatch paths still living in vm.cc.

#include "vm/vm_exec.h"

#include <sstream>
#include <string>
#include <thread>

namespace lang {
namespace vm {

// Short thread-id string for coroutine-lifecycle traces (raw thread id, so
// main/worker slices are distinguishable in AL_CO_TRACE output). Only used
// under AL_CO_TRACE.
inline std::string GetTidStr() {
  std::ostringstream oss;
  oss << std::this_thread::get_id();
  return oss.str();
}

// Exception-safe save/restore of the slice fault-classification markers
class SliceFaultClassifyGuard {
 public:
  SliceFaultClassifyGuard(VMExec &exec, HeapFrame *driveTarget, bool noObserver)
      : exec_(exec), savedDrive_(exec.observerDriveTarget_), savedNoObserver_(exec.sliceNoObserver_) {
    exec_.observerDriveTarget_ = driveTarget;
    exec_.sliceNoObserver_ = noObserver;
  }
  ~SliceFaultClassifyGuard() {
    exec_.observerDriveTarget_ = savedDrive_;
    exec_.sliceNoObserver_ = savedNoObserver_;
  }
  SliceFaultClassifyGuard(const SliceFaultClassifyGuard &) = delete;
  SliceFaultClassifyGuard &operator=(const SliceFaultClassifyGuard &) = delete;

 private:
  VMExec &exec_;
  HeapFrame *savedDrive_;
  bool savedNoObserver_;
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_CORE_CORO_INTERNAL_H__
