#!al
# Guard: calling a function stored behind a subscript -- arr[0]() -- must
# work like the documented call forms (SPEC 6.3 chaining covers f(a)(b);
# containers of callables are first-class function values).
#
# Today the parser rejects the call suffix after a subscript expression with
# "can not handle token: [Separator: (]"; the parenthesized workaround
# (arr[0])() works. Desired: arr[0]() parses and calls. See reviews/issues/
# for the matching entry.

arr = [function() {
    return 42
}]
assert(arr[0]() == 42, "call suffix on subscript result must invoke the function")

d = {"k": function(n) {
    return n * 2
}}
assert(d["k"](21) == 42, "call suffix on dict subscript result")

<: "PASS: subscript call"
