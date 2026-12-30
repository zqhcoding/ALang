#!al
# Guard: a subclass defined by one eval call inherits from a parent class
# defined by an earlier eval call, and the inherited method still reads
# the instance attributes. The method-table rebase only covered a parent
# and child defined inside one eval string; across two eval calls the
# inherited method raised AttributeError on the subclass instance.

eval("class A { v = 7 function GetV() { return this.v } }")
eval("class B(A) { w = 9 function GetW() { return this.w } }")
b = B()
assert(b.GetW() == 9, "the subclass's own method dispatches")
assert(b.GetV() == 7, "the inherited method reads the instance attribute")
assert(b.v == 7, "the inherited attribute initializer runs")
println("PASS eval-defined subclass across two eval calls")
