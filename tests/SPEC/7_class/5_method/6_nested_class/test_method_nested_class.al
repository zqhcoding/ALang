#!al
# class defined inside method
class Outer {
  function MakeInner() {
    class Inner { val = 99 }
    return Inner()
  }
}
o = Outer()
i = o.MakeInner()
assert(i.val == 99)
<: "PASS: nested class in method\n"
