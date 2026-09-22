# Cross-module ParentName.Method() shapes: positional args, kwargs, defaults,
# override dispatch, parent-body this dispatch, this-free parent bodies.
# SPEC 7.9.4: implicit this stays the current instance in every form.
import super_call_matrix_lib.Base
import super_call_matrix_lib.Grand
import super_call_matrix_lib.BaseCtl

class Sub(Base) {
  w = 0
  function Ping() { return "sub" }
  function T1() { return Grand.GTouch() }
  function T2() { return Base.Add(2, 3) }
  function T3() { return Base.AddKw(1, b = 4) }
  function T4() { return Base.AddKw(2) }
  function T5() { return Base.Pure() }
  function T6() { return Base.Dispatch() }
}

class Overrider(Base) {
  function Touch() {
    this.v += 1000
    return this.v
  }
  function CallBase() { return Base.Touch() }
}

# 1. basic this-attr access (the committed repro, assert form)
s1 = Sub()
assert(s1.Touch() == 1, "cross-module Base.Touch() returns updated v")

# 2. inherited grandparent method, this-attr access
s2 = Sub()
assert(s2.GTouch() == 1, "cross-module Grand.GTouch() via inheritance")

# 3. explicit grandparent call through the imported grand class
s3 = Sub()
assert(s3.T1() == 1, "explicit Grand.GTouch() binds this to the instance")

# 4. positional args + this-attr access
s4 = Sub()
assert(s4.T2() == 5, "parent method with positional args mutates this")

# 5. kwargs reorder + this-attr access
s5 = Sub()
assert(s5.T3() == 5, "parent method with kwargs mutates this")

# 6. kwargs with default left implicit
s6 = Sub()
assert(s6.T4() == 12, "parent method default arg + this mutation")

# 7. this-free parent body returns a constant
s0 = Sub()
assert(s0.T5() == 7, "this-free parent method via explicit call")

# 8. parent body calling this.other(): instance dispatch, this carries over
s7 = Sub()
assert(s7.T6() == 101, "parent body this.Touch() stays on the instance")

# 9. override: Base.Touch() must run Base's body, not the override
o1 = Overrider()
assert(o1.CallBase() == 1, "explicit Base.Touch() skips the override")

# 10. override visible through plain dispatch
o2 = Overrider()
assert(o2.Touch() == 1000, "plain dispatch runs the overriding body")

# 11. same-module control: qualified parent call inside the defining module
ctl = BaseCtl()
assert(ctl.Run() == 1, "same-module control: BaseCtl calls GTouch with this")

print("super call matrix OK")
