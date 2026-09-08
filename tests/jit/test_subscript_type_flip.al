#!al
# Float subscript-load type-check exit (the 8-byte in-flight fixup on x86):
# a list element flips float -> int (via an interpreted fallback METHOD
# call, so the flip lands after the trace compiles) under a traced
# float-typed subscript load; the element-type guard fires, the side exit
# resumes via SafeResumePc, and the re-recorded int-typed subscript keeps
# the values exact: 1.5 for the first 3000 iterations, 7 after.
# The list must be a LOCAL (an IR_PTR entity): a direct `ab.arr` attr load
# on a parameter object has no flat-attr mapping and aborts recording, and
# a list-valued attr cannot be returned through method inlining (the
# inliner only supports int/float attrs) — hence the Get() outside the
# loop. The flip must be a METHOD on a receiver — a plain function call
# compiles to Inst_CallDirect, which the trace pre-scan rejects.
class ArrBox {
    arr = [1.5]
    function Flip(n) {
        if n == 3000 { self.arr[0] = 7 }
    }
    function Get() { return self.arr }
}
function work(ab, lst) {
    s = 0.0
    i = 0
    while i < 60000 {
        ab.Flip(i)
        s = s + lst[0]
        i += 1
    }
    return s
}
ab = ArrBox()
lst = ab.Get()
r = work(ab, lst)
assert(r == 403500.0)
<: "subscript type flip test passed"
