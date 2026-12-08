#!al
# Guard: concurrent imports of one module see a single instance. Two
# coroutines executing the same function-scoped import while the first body
# is still initializing used to push a second body frame: the registry lists
# the codes at load time but the namespace cache is written only when the
# body retires, so the window import replayed the top-level side effects and
# bound each coroutine to a different namespace object (each coroutine
# observed only its own append through its own list, and a later top-level
# import landed on whichever instance finished last). The in-flight wait
# parks the window import; on wake it re-executes the instruction and binds
# the cached namespace. The fixture records one "init" mark at body time,
# so the shared list must carry exactly the body's single initialization
# plus both visits - any replay of the body shows up as a duplicate mark.
import time

function Go(tag) {
    import concurrent_import_fixture
    concurrent_import_fixture.Visit(tag)
    return concurrent_import_fixture.marks
}

c1 = co Go("a")
c2 = co Go("b")
l1 = c1.result
l2 = c2.result
import concurrent_import_fixture

failures = ""
checkMarks = func(marks, label) {
    extern failures
    if len(marks) != 3 {
        failures += label + ": expected exactly three marks, got: " + str(marks) + "; "
        return
    }
    if marks[0] != "init" {
        failures += label + ": the body initialization mark must come first, got: " + str(marks) + "; "
    }
    bodyRuns = 0
    visitsA = 0
    visitsB = 0
    for m : marks {
        if m == "init" {
            bodyRuns += 1
        }
        if m == "a" {
            visitsA += 1
        }
        if m == "b" {
            visitsB += 1
        }
    }
    if bodyRuns != 1 {
        failures += label + ": the module body must run exactly once, got " + str(bodyRuns) + " runs; "
    }
    if visitsA != 1 || visitsB != 1 {
        failures += label + ": both visits must land exactly once, got a=" + str(visitsA) + " b=" + str(visitsB) + "; "
    }
}
checkMarks(l1, "first coroutine")
checkMarks(l2, "second coroutine")
checkMarks(concurrent_import_fixture.marks, "top-level import")

assert(failures == "", failures)
<: "PASS: concurrent imports bind one module instance"
