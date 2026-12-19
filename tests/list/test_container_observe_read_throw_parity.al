#!al
# Guard: an exception thrown inside an observeRead callback must surface as
# that exception. Building the error text with str(container) inside the
# callback is itself a re-entrant read, and the re-entrancy guard used to
# REPLACE the user's exception with the re-entrancy error, making the real
# error unreportable.
d = {"k": 1}
d.observeRead(function(c, key) {
    throw "bad key: " + str(c)
})
caught = ""
try {
    x = d["k"]
} catch e {
    caught = str(e)
}
assert(caught.contains("bad key"), "the user's exception was masked by the re-entrancy guard: "
    + caught)
println("PASS observe read throw parity")
