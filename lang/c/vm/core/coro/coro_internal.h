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

// Iterator factory (defined in vm.cc; moves to core/ops/iterator.cc with
// the iterator module). Shared by the generator and intrinsic paths.
Iterator *CreateIterator(IteratorKind kind, GcHeader *container, Object *ownerObj = nullptr);

// Slot comparison used by the compare instructions (defined in vm.cc;
// moves to core/ops/arith_compare.cc with the instruction modules).
bool CompareSlots(const Slot &lhs, const Slot &rhs, ssize_t compareOp);

// Attribute lazy-fill for class instances (defined in vm.cc; moves to
// core/ops/class_ops.cc with the class instruction module).
void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode);

// Iterator source resolution (defined in vm.cc; moves to
// core/ops/iterator.cc with the iterator module).
Iterator *SourceIteratorFromSlot(const Slot &slot);

}  // namespace vm
}  // namespace lang
#endif  // __VM_CORE_CORO_INTERNAL_H__
