# Bare rethrow preserves the exception type for outer typed catches, and a
# bare `throw` with no active exception reports a guiding error.
import fs

caught = ""
try {
    try {
        fs.readFile("/nonexistent_rethrow_type_guard")
    } catch e {
        throw
    }
} catch e2 : FileNotFoundError {
    caught = "typed"
} catch e2 {
    caught = "generic"
}
assert(caught == "typed", "bare rethrow must preserve the exception type, got: " + caught)

# Raw user values round-trip through a bare rethrow.
caughtValue = ""
try {
    try {
        throw "boom"
    } catch e {
        throw
    }
} catch e2 {
    caughtValue = e2
}
assert(caughtValue == "boom", "bare rethrow must preserve the raw value, got: " + caughtValue)

# Bare `throw` outside any catch is a clear error, not an empty message.
function ExpectNoActive() {
    try {
        throw
        return "should_have_thrown"
    } catch e : RuntimeError {
        return e.message
    }
}
r = co ExpectNoActive()
assert(r.result == "rethrow: no active exception", "bare throw without an active exception must report it, got: " + r.result)

<: "PASS"
