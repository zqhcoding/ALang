#!al
# Guard: a function definition inside a loop body must behave like the
# assignment form of the same binding: closures created before the definition
# see the definition once it exists (no runtime NameError from a deferred
# name lookup), and re-defining the function in the next iteration rebinds
# per iteration like an assignment does.
function Build() {
    fns = []
    for i : range(2) {
        fns.append(function() { return H() })
        function H() { return i * 10 }
    }
    return fns
}
fns = Build()
assert(fns[0]() == 0, "first-iteration closure must see that iteration's H: got " + str(fns[0]()))
assert(fns[1]() == 10, "second-iteration closure must see that iteration's H: got " + str(fns[1]()))
println("PASS loop function definition capture")
