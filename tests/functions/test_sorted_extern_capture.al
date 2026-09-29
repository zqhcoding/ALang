# Repro: a key-function closure passed to the sorted() builtin does not see
# a variable captured via `extern` -- the key behaves as if the captured
# variable were at its default (void), so the branch on it never fires.
#
# The identical computation performed OUTSIDE sorted() is correct, and the
# same closure shape without any captured variable sorts correctly, which
# isolates the problem to the extern capture inside the sorted key function.
#
# Expected: "10,2" (descending by the numeric value, via the captured mode).
# Observed: "2,10" (the mode branch never fires; keys fall back to str(v)).

failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

function Key(v, mode) {
    if mode == "desc" {
        return 1000000000000 - v
    }
    return v
}

items = [{"v": 10}, {"v": 2}]
mode = "desc"

# sanity: the same key math outside sorted() is correct
Check("outside", Key(10, mode) == 999999999990 && Key(2, mode) == 999999999998)

# via sorted() with an extern-captured variable
out = sorted(items, function(x) {
    extern mode
    return Key(x["v"], mode)
})
got = ""
for x : out {
    got += str(x["v"])
}
Check("sorted-desc", got == "102")

# control: the same shape without any captured variable sorts correctly
out2 = sorted(items, function(x) { return 1000000000000 - x["v"] })
got2 = ""
for x : out2 {
    got2 += str(x["v"])
}
Check("sorted-nocapture", got2 == "102")

if failures > 0 {
    <: "REPRO FAILED: " + str(failures) + " check(s) failed"
    exit(1)
}
<: "PASS: extern capture inside sorted key functions verified"
