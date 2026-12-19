#!al
# Guard: a hot function-frame loop that stores an arithmetic expression into a
# this-receiver attribute must work identically under the JIT and the
# interpreter. The compiled store path used to type-smash the receiver slot:
# int-valued expressions raised a false TypeError, float-valued expressions
# crashed with SIGSEGV. The loop must stay in a function frame with enough
# back-edges to trace (module-frame loops never compile by design).
class Holder {
    wi = 1
    wf = 1.5
    function FillInt(n) {
        i = 0
        while i < n {
            self.wi = i + 7
            i += 1
        }
        return self.wi
    }
    function FillFloat(n) {
        i = 0
        while i < n {
            self.wf = self.wf + 1.0
            i += 1
        }
        return self.wf
    }
}
h = Holder()
r = h.FillInt(4000)
assert(r == 4006, "int store path wrong: " + str(r))
rf = h.FillFloat(4000)
assert(rf == 4001.5, "float store path wrong: " + str(rf))
println("PASS jit receiver store")
