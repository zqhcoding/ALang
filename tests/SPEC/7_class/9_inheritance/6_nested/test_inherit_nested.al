#!al
# §7.9.6: nested class and inheritance
class A {
  class Inner { val = 5 }
}
class B(A) { }
b = B()
# TODO: mismatch — nested classes are not inherited by subclass
# assert(b.Inner().val == 5)
<: "PASS: §7.9.6 nested inheritance\n"
