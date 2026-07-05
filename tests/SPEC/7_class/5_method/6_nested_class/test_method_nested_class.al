#!al
# §7.5.6: class defined inside method
class Outer {
  function MakeInner() {
    class Inner { val = 99 }
    return Inner()
  }
}
o = Outer()
i = o.MakeInner()
assert(i.val == 99)
<: "PASS: §7.5.6 nested class in method\n"
