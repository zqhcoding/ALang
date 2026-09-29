# Repro: when ONE function contains MULTIPLE closures that capture the same
# outer variable via `extern`, only the first closure resolves the name to
# the outer binding; every subsequent closure warns
#     extern '<name>' resolves to no outer variable; assignment creates a
#     module-level global (spec 6.7)
# and reads void instead, silently changing behavior.
#
# Expected: both sorts inside Run() see flag=="desc" and produce "102".
# Observed: the first sort is "102", the second emits the warning above and
# produces "210" (branch never fires).

failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

function Key(v, flagV) {
    if flagV == "desc" {
        return 1000000000000 - v
    }
    return v
}

# One function, two same-shaped closures capturing the same parameter.
function RunBoth(items, flag) {
    first = sorted(items, function(x) {
        extern flag
        return Key(x["v"], flag)
    })
    second = sorted(items, function(x) {
        extern flag
        return Key(x["v"], flag)
    })
    return [first, second]
}

items = [{"v": 10}, {"v": 2}]
pair = RunBoth(items, "desc")

s1 = ""
for x : pair[0] {
    s1 += str(x["v"])
}
Check("first-closure", s1 == "102")

s2 = ""
for x : pair[1] {
    s2 += str(x["v"])
}
Check("second-closure", s2 == "102")

if failures > 0 {
    <: "REPRO FAILED: " + str(failures) + " check(s) failed"
    exit(1)
}
<: "PASS: repeated extern captures verified"
