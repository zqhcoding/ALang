# Cross-module multiple inheritance: both parents imported, qualified calls
# to each must bind this to the instance (SPEC 7.9.4).
import super_call_multi_lib.BaseA
import super_call_multi_lib.BaseB

class Sub(BaseA, BaseB) {
  function CallA() { return BaseA.Mark() }
  function CallB() { return BaseB.Mark() }
}

s = Sub()
assert(s.CallA() == 1, "BaseA.Mark() via cross-module parent call")
assert(s.CallB() == 1, "BaseB.Mark() via cross-module parent call")
assert(s.a == 1 && s.b == 1, "each parent method mutated its own attr")

print("super call multi OK")
