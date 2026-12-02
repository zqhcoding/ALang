// Native wait-point protocol entry points (implementation in
// core/mn/scheduler.cc; the contract comment lives there): bracket a long
// BLOCKING syscall executed inline on an executor thread so the GC safepoint
// quorum can treat the thread as quiescent. Declared in a lightweight header
// because translation units compiled outside the full VM include set (the ut
// harness builds core/io directly) reach the protocol without vm.h.
#ifndef __LANG_VM_NATIVE_WAIT_H__
#define __LANG_VM_NATIVE_WAIT_H__

namespace lang {
namespace vm {
void ExecutorNativeWaitBegin();
void ExecutorNativeWaitEnd();

// Test injection (see the definition in core/mn/scheduler.cc): parks the
// MAIN executor inside a registered native wait or a bare sleep for a
// deterministic watchdog-escalation shape. Zero cost when the env is unset.
void MaybeSimulateMainThreadStall();
}  // namespace vm
}  // namespace lang

#endif  // __LANG_VM_NATIVE_WAIT_H__
