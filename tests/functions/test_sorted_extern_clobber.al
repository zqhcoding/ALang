# Regression: a closure passed to the sorted() builtin captures an outer
# variable via `extern` and branches on it inside the key computation.
#
# This used to fail because the sorted() intrinsic ignored the positional
# key argument entirely (the key function was never called), so the sort
# fell back to comparing the string representation of the elements
# ("A.TXT,b.txt,c.al"). The captured flag was never at fault.
#
# The key function inverts the size (1000000000000 - size), so ascending
# key order equals descending size. sorted() is a stable sort (ties keep
# their original relative order, matching the documented list.sort() ordering), so
# the size-2 tie keeps b.txt before A.TXT.
#
# Expected: "c.al,b.txt,A.TXT" (descending by size via the captured flag,
# ties stable). Broken build: "A.TXT,b.txt,c.al" (key never called).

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
Check("extern-capture", sb == "c.al,b.txt,A.TXT,")
<: "broken=" + sb

if failures > 0 {
    <: "REPRO FAILED: sorted key function with extern capture not applied"
    exit(1)
}
<: "PASS: sorted extern capture verified"
