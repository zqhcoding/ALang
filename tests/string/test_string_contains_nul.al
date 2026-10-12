#!al
# Test: str.contains with a needle whose first byte is NUL
#
# Bug: "abc".contains("\x00") returns true.
#
# Intended (spec 8.x string methods): contains(sub) reports whether the
# substring occurs; "abc" contains no NUL byte, so the answer must be
# false. find(sub) with the same needle correctly returns -1.
#
# Observed: contains returns true for any needle that starts with NUL
# (and true for needles that merely embed NUL after a matching prefix is
# absent), while find behaves correctly. The two methods disagree on the
# same needle.
#
# Root-cause direction: the search-method family (contains, startsWith,
# endsWith, replace, split, count, strip/lstrip/rstrip with-arg) bound the
# needle via c_str() -- the C-string overload truncates the needle at its
# first NUL byte, degrading it to "" whose find result is 0 (found).
# find() itself uses the length-aware overload and is unaffected.
#
# Expected after the fix: every Check below passes and the script exits 0.

nul = "\x00"

# Baseline: the escape itself parses to one NUL codepoint.
assert(len(nul) == 1)

# The defect: a needle starting with NUL must not be found in clean text.
if "abc".contains(nul) {
    print("FAIL: contains(NUL) true on clean text")
    assert(false)
}
print("PASS: contains(NUL) false on clean text")

# Contrast: find is length-aware and already correct.
if "abc".find(nul) != -1 {
    print("FAIL: find(NUL) found in clean text")
    assert(false)
}
print("PASS: find(NUL) -1 on clean text")

# Sanity: a text that really contains NUL is reported by both APIs.
dirty = "a" + nul + "b"
if !dirty.contains(nul) {
    print("FAIL: contains(NUL) missed real NUL")
    assert(false)
}
if dirty.find(nul) != 1 {
    print("FAIL: find(NUL) wrong index")
    assert(false)
}
print("PASS: both APIs report real NUL")

# Multi-byte needle starting with NUL: same truncation class.
if "abc".contains(nul + "z") {
    print("FAIL: contains(NUL+z) true on clean text")
    assert(false)
}
print("PASS: contains(NUL+z) false on clean text")

# Family audit: the same c_str() truncation class across the other search
# methods (fixed together with contains).
if "abc".startsWith(nul) || "abc".startsWith(nul + "z") {
    print("FAIL: startsWith(NUL*) true on clean text")
    assert(false)
}
print("PASS: startsWith(NUL*) false on clean text")

if "abc".endsWith(nul) || "abc".endsWith("z" + nul) {
    print("FAIL: endsWith(NUL*) true on clean text")
    assert(false)
}
print("PASS: endsWith(NUL*) false on clean text")

if "abc".replace(nul + "z", "Q") != "abc" {
    print("FAIL: replace(NUL+z) changed clean text")
    assert(false)
}
if "abc".replace("a", nul + "z") != (nul + "z" + "bc") {
    print("FAIL: replace(NUL) wrong replacement payload")
    assert(false)
}
print("PASS: replace handles NUL in search and replacement")

parts = ("a" + nul + "b").split(nul)
assert(len(parts) == 2)
assert(parts[0] == "a" && parts[1] == "b")
print("PASS: split keeps NUL delimiter")

assert(("a" + nul + "a" + nul).count(nul) == 2)
print("PASS: count(NUL) == 2")

assert("abc".strip(nul) == "abc")
assert((nul + "abc").strip(nul) == "abc")
assert((nul + "abc").lstrip(nul) == "abc")
assert(("abc" + nul).rstrip(nul) == "abc")
print("PASS: strip family keeps NUL prefix/suffix")

print("DONE")
