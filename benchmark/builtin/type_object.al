# Benchmark: Builtin - type() on a user-class instance plus name compare
# The runtime type-dispatch idiom: read the object's type descriptor, then
# compare its name against a constant class name in a hot loop.
class Cell {
}
function bench_type_object() {
    n = 1000000 : int
    obj = Cell()
    hits = 0 : int
    i = 0 : int
    while i < n {
        t = type(obj)
        if t.name == "Cell" {
            hits = hits + 1
        }
        i = i + 1
    }
    <: hits
}
bench_type_object()
