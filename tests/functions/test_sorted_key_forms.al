# Coverage for the sorted() key/reverse argument forms (SPEC builtin table:
# `sorted(arr, key, reverse)` -> `(list[, function[, bool=false]]) -> list`).
#
# The positional key argument used to be silently ignored by the intrinsic
# (only the key=/reverse= keyword forms were honored), so every positional
# call fell back to comparing element string representations. Each case
# below uses data whose key-based order differs from that fallback order.

failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

function Neg(x) {
    return 0 - x
}

function Len(x) {
    return len(x)
}

function Half(x) {
    return x / 2
}

# --- positional key function ---

Check("pos-closure", str(sorted([1, 2, 3], function(x) { return 0 - x })) == "[3, 2, 1]")
Check("pos-topfn", str(sorted([1, 2, 3], Neg)) == "[3, 2, 1]")
Check("pos-str-key", str(sorted(["bb", "a", "ccc"], Len)) == "[a, bb, ccc]")
Check("pos-float-key", str(sorted([3, 1.5, 2], Half)) == "[1.5, 2, 3]")

# void in the positional key slot means "no key" (like omitting it)
Check("pos-void-key", str(sorted([2, 1, 3], void)) == "[1, 2, 3]")

# --- positional reverse (third argument) ---

Check("pos-key-rev", str(sorted([1, 2, 3], Neg, true)) == "[1, 2, 3]")
Check("pos-keyfn-rev", str(sorted([1, 2, 3], function(x) { return x }, true)) == "[3, 2, 1]")
Check("pos-void-key-rev", str(sorted([1, 2, 3], void, true)) == "[3, 2, 1]")

# --- keyword forms still work ---

Check("kw-key", str(sorted([1, 2, 3], key=Neg)) == "[3, 2, 1]")
Check("kw-rev", str(sorted([1, 2, 3], reverse=true)) == "[3, 2, 1]")
Check("kw-key-rev", str(sorted([1, 2, 3], key=Neg, reverse=true)) == "[1, 2, 3]")

# --- stability: ties keep their original relative order (spec 8.7.8) ---

recs = [{"n": "b", "s": 2}, {"n": "a", "s": 2}, {"n": "c", "s": 1}]
ByS = function(e) { return e["s"] }
names = function(lst) {
    out = ""
    for e : lst {
        out += e["n"]
    }
    return out
}
Check("stable-asc", names(sorted(recs, ByS)) == "cba")
# reverse=true must stay stable (not mirror the ascending result)
Check("stable-rev", names(sorted(recs, ByS, true)) == "bac")
Check("stable-rev-kw", names(sorted(recs, key=ByS, reverse=true)) == "bac")

# --- error cases ---

function ExpectTypeError(name, fn) {
    threw = false
    try {
        fn()
    } catch e {
        threw = str(e).find("TypeError") >= 0
    }
    Check(name, threw)
    return void
}

ExpectTypeError("dup-pos-kw-key", function() { return sorted([1, 2], Neg, key=Neg) })
ExpectTypeError("dup-pos-kw-rev", function() { return sorted([1, 2], Neg, true, reverse=true) })
ExpectTypeError("key-not-fn", function() { return sorted([1, 2], true) })
ExpectTypeError("too-many-args", function() { return sorted([1, 2], Neg, true, 9) })
ExpectTypeError("no-args", function() { return sorted() })

# --- purity: returns a new list, original untouched ---

src = [3, 1, 2]
out = sorted(src, Neg)
Check("new-list", str(src) == "[3, 1, 2]" && str(out) == "[3, 2, 1]")
out[0] = 99
Check("no-alias", str(src) == "[3, 1, 2]")

# --- edge sizes ---

Check("empty", str(sorted([], Neg)) == "[]")
Check("single", str(sorted([7], Neg)) == "[7]")
Check("two-elems", str(sorted([2, 1], function(x) { return 0 - x })) == "[2, 1]")

if failures > 0 {
    <: "FAILED: " + str(failures) + " sorted() argument-form check(s) failed"
    exit(1)
}
<: "PASS: sorted() key/reverse argument forms verified"
