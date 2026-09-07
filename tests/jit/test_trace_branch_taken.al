#!al
# Trace-coverage repro (audit): a conditional branch TAKEN during recording
# aborts the trace through the COMPARE_JUMP_INST macro hook — it fires on any
# taken non-fused compare-jump while jitRecording_ is set, without a
# frame-depth check and without letting RecordInstruction's guarded-branch
# recording path run. The non-fused shape needs stack operands, so the
# condition compares an INLINED call result: at record time b.Get() is ~1000,
# `== 3000` is false, JumpFalse is TAKEN -> recording aborts and the loop is
# marked untraceable forever. (A `local == const` condition does NOT hit this
# — it fuses to CompareLocalConstJumpFalse, whose handler has no hook.)
#
# The program's VALUES are correct either way (coverage bug, not correctness)
# — the .jitdump marker asserts the loop is actually traced: the harness runs
# it a second time with --jit-dump and the .expected file requires "Trace IR"
# in the combined output. RED at commit time (no Trace IR — observed, lldb:
# TraceRecorder::Abort from InstCompareJumpFalse); green once the macro hook
# lets the recorder handle taken branches.
class Box {
    n = 0
    function Bump() { self.n = self.n + 1 }
    function Get() { return self.n }
}
function work(b) {
    s = 0
    i = 0
    while i < 60000 {
        b.Bump()
        if b.Get() == 3000 { s = s + 1000 } else { s = s + 1 }
        i += 1
    }
    return s
}
b = Box()
r = work(b)
assert(r == 60999)
<: r
