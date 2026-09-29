# Repro: a closure passed to the sorted() builtin captures an outer variable
# via `extern`, but the captured value reads as void inside the key
# function -- the branch on it never fires and the sort falls back to
# insertion/name order.
#
# The trigger is codegen-shape sensitive: the same capture works in some
# files (see test_sorted_extern_capture.al for a passing int-key control;
# key functions calling into dict fields break it) and co-locating a
# passing shape with a failing one in one file can poison both. That
# sensitivity itself points at a capture-slot allocation/clobber defect.
#
# Expected: sorting by the size key through the captured flag yields
#   "c.al,A.TXT,b.txt" (descending by size, flag=="size" branch fires).
# Observed: "A.TXT,b.txt,c.al" (branch never fires; flag reads void).

failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

function KeyBroken(e, flagV) {
    if flagV == "size" {
        return 1000000000000 - e["size"]
    }
    return "z" + e["name"]
}

function SortBroken(items, flag) {
    return sorted(items, function(x) {
        extern flag
        return KeyBroken(x, flag)
    })
}

items = [
    {"name": "b.txt", "size": 2},
    {"name": "A.TXT", "size": 2},
    {"name": "c.al", "size": 10}
]
rb = SortBroken(items, "size")
sb = ""
for x : rb {
    sb += x["name"] + ","
}
Check("extern-capture", sb == "c.al,A.TXT,b.txt,")
<: "broken=" + sb

if failures > 0 {
    <: "REPRO FAILED: extern capture inside sorted key function reads void"
    exit(1)
}
<: "PASS: sorted extern capture verified"
