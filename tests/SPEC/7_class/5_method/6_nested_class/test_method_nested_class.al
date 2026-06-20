#!al
# §7.5.6: class defined inside method
class Outer {
  function makeInner() {
    class Inner { val = 99 }
    return Inner()
  }
}
o = Outer()
i = o.makeInner()
assert(i.val == 99)
<: "PASS: §7.5.6 nested class in method\n"
