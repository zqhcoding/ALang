#!al
# Guard: the string/bytes surface stays linear, faithful and guiding. for-in
# and iter() walk strings through the sequential anchor (a 200k-character
# loop finishes in milliseconds instead of minutes), find() wraps a negative
# start like every other index form, eval's env sync crosses values by
# reference without rewriting the caller's containers, and the property
# guidance chain ends at '.len' instead of looping through a nonexistent
# '.length' property.
import time

failures = ""

# Arm 1: large-string iteration is linear.
big = ("中x").repeat(100000)
t0 = time.monotonic()
count = 0
for ch : big {
    count += 1
}
elapsed = (time.monotonic() - t0) * 1000
if count != 200000 {
    failures += "for-in lost characters; got " + str(count) + "; "
}
if elapsed > 5000 {
    failures += "for-in over 200k characters took " + str(int(elapsed)) + "ms (quadratic walk); "
}

# Arm 2: find() wraps a negative start.
if "abcabc".find("a", -3) != 3 {
    failures += "negative find start did not wrap; got: " + str("abcabc".find("a", -3)) + "; "
}
if "abcabc".find("a", -100) != 0 {
    failures += "over-negative find start did not clamp to 0; "
}

# Arm 3: eval env sync keeps the caller's data faithful.
nul = chr(0)
lst = ["a" + nul + "b"]
r = eval("lst[0].len", {"lst": lst})
if r != 3 {
    failures += "eval saw a truncated env string; got: " + str(r) + "; "
}
if lst[0].len != 3 {
    failures += "eval env sync rewrote the caller's container; got: " + str(lst[0].len) + "; "
}
d = {}
d[nul + "a"] = 1
d[nul + "ab"] = 2
if d.len != 2 {
    failures += "NUL-prefixed keys merged; "
}

# Arm 4: the property guidance chain ends at '.len'.
msg = ""
try {
    "abc".length()
} catch e : AttributeError {
    msg = str(e)
}
if !msg.contains("'.len'") {
    failures += ".length() guidance does not point at '.len'; got: " + msg + "; "
}
msg = ""
try {
    "abc".bytLen()
} catch e : AttributeError {
    msg = str(e)
}
if !msg.contains("byteLen") {
    failures += "a byteLen near-miss does not suggest 'byteLen'; got: " + msg + "; "
}

assert(failures == "", failures)
<: "test_string_surface_family: PASS"
