#!al
# Guard: a filter predicate's result follows the language truth table that
# conditions use. A container or a class instance is not usable as a
# condition and raises TypeError there; filter used to treat any such value
# as true and kept every element.

function Rejects(fn) {
    raised = false
    try {
        fn()
    } catch e : TypeError {
        raised = true
    }
    return raised
}

assert(Rejects(function() { return [1, 2].filter(function(x) { return [] }) }), "list.filter accepted a list result")
assert(Rejects(function() { return [1, 2].filter(function(x) { return {} }) }), "list.filter accepted a dict result")
assert(Rejects(function() { return {"a": 1, "b": 2}.filter(function(k, v) { return [] }) }), "dict.filter accepted a list result")
# List equality compares by identity in this language, so the numeric case
# checks the kept elements one by one.
kept = [1, 2, 3, 4].filter(function(x) { return x % 2 })
assert(kept.len == 2 && kept[0] == 1 && kept[1] == 3, "numeric truth must keep working")
println("PASS filter follows the condition truth table")
