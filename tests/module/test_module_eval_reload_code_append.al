#!al
# Guard: the code table has two concurrent writers - module import/reload
# (serialized under the import mutex) and eval (serialized under the
# lazy-cache mutex). Each writer reads the table length as its append base
# index and appends compiled codes; workers additionally read the published
# length at every slice start for the frame-code sanity check. Before the
# length was published atomically and both writers shared one append lock,
# the writers raced each other and every unsynchronized reader raced the
# appends. Under ThreadSanitizer this test must produce no data-race
# report; in every build the assertions prove the appended codes stay
# consistent and both writers keep returning correct results.

function EvalWorker(rounds) {
    seen = 0
    for i : range(rounds) {
        # A distinct source per round: every eval appends a fresh code pair.
        v = eval(str(i) + " + " + str(i * 2) + " + 7")
        assert(v == i + i * 2 + 7, "eval mismatch at round " + str(i) + ": got " + str(v))
        seen += 1
    }
    return seen
}

function ReloadWorker(rounds) {
    import concurrent_import_fixture
    seen = 0
    for i : range(rounds) {
        # Every reload appends a full new code generation for the module.
        ns = reload("concurrent_import_fixture")
        assert(ns != void, "reload returned void at round " + str(i))
        assert(ns.Visit != void, "reload lost the module function at round " + str(i))
        seen += 1
    }
    return seen
}

evalCount = 0
reloadCount = 0
e1 = co EvalWorker(40)
r1 = co ReloadWorker(25)
evalCount = e1.result
reloadCount = r1.result
assert(evalCount == 40, "eval worker lost rounds: " + str(evalCount))
assert(reloadCount == 25, "reload worker lost rounds: " + str(reloadCount))

# After the churn the table must still serve both entry points correctly.
assert(eval("6 * 7") == 42, "eval broken after concurrent appends")
import concurrent_import_fixture
assert(concurrent_import_fixture.Visit("post") != void, "import broken after concurrent appends")

<: "PASS: eval and reload append codes concurrently without corruption"
