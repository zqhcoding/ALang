#!al
# The recordedTrue direction of taken-branch recording (audit follow-up):
# the condition is TRUE at record time (the trace linearly follows the
# then-path — which for an if WITHOUT else has no trailing forward jump;
# an if/else then-path ends in a forward jump over the else block and
# aborts recording, a pre-existing conservative limitation), and the guard
# fires when the condition flips FALSE — the side exit resumes at the JUMP
# TARGET (the post-if point), which is where the interpreter would be.
# Non-fused shape (an inlined call result as the operand). The sum must
# stay exact: +1 while n < 5000, nothing after.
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
        if b.Get() < 5000 { s = s + 1 }
        i += 1
    }
    return s
}
b = Box()
r = work(b)
assert(r == 4999)
<: r

