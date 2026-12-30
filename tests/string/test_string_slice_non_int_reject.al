#!al
# Guard: a slice bound that is not an integer is a TypeError for every slice
# form. list.slice already rejects it; str.slice and the subscript slice
# a[start:end:step] silently treated a non-integer bound as omitted and
# returned the whole object. SPEC 9.7.16 states the string and list slice
# methods and the subscript form share one contract.

s = "hello world"
function Rejects(fn) {
    raised = false
    try {
        fn()
    } catch e : TypeError {
        raised = true
    }
    return raised
}

assert(Rejects(function() { return s.slice("1", "4") }), "str.slice accepted string bounds")
assert(Rejects(function() { return s.slice(0, 5, 2.0) }), "str.slice accepted a float step")
a = [1, 2, 3, 4, 5]
assert(Rejects(function() { return a["1":"4"] }), "the subscript slice accepted string bounds")
assert(Rejects(function() { return a[1.0:4.0] }), "the subscript slice accepted float bounds")
assert(Rejects(function() { return a[1:4:2.0] }), "the subscript slice accepted a float step")
println("PASS slice bounds reject non-integers")
