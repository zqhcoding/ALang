# Test for-in over every iterable shape and the iterator protocol (SPEC 5.2.2)
# - List (T8 hoisted path + generic path with a mutating body)
# - String (codepoint elements) and Bytes (byte elements)
# - Lazy iterator pipelines: filter/map over range
# - break/continue cursor semantics on the iterator path
# - Non-iterable rejection: RuntimeError, not a crash or silent skip
import sys

# --- List: read-only body (T8 len-hoisted path) ---
s1 = 0
lst = [1, 2, 3, 4]
for x : lst {
    s1 = s1 + x
}
assert(s1 == 10, "T8 list sum mismatch: " + str(s1))

# --- List: body mutates the list (generic path, .len re-read per round) ---
lst2 = [1, 2, 3]
seen2 = []
for x : lst2 {
    seen2.push(x)
    if x == 1 {
        lst2.append(99)
    }
    if seen2.len > 10 {
        break
    }
}
# The appended 99 becomes visible because .len is re-read each round
assert(seen2.len == 4, "mutation visibility mismatch: " + str(seen2.len))
assert(seen2[3] == 99, "appended element should be iterated: " + str(seen2[3]))

# --- inline list ---
s2 = 0
for x : [5, 6, 7] {
    s2 = s2 + x
}
assert(s2 == 18, "inline list sum mismatch: " + str(s2))

# --- String: codepoint elements ---
chars = []
for c : "héllo" {
    chars.push(c)
}
assert(chars.len == 5, "string for-in element count mismatch: " + str(chars.len))
assert(chars[0] == "h", "string for-in first element: " + chars[0])
assert(chars[1] == "é", "string for-in must yield full codepoints, got: " + chars[1])
assert(chars[4] == "o", "string for-in last element: " + chars[4])

# --- Bytes: byte elements (bytes(str) UTF-8-encodes; ASCII keeps 1:1) ---
b = bytes("AB")
bsum = 0
bcount = 0
for v : b {
    bsum = bsum + v
    bcount = bcount + 1
}
assert(bcount == 2, "bytes for-in count mismatch: " + str(bcount))
assert(bsum == 131, "bytes for-in sum mismatch: " + str(bsum))  # 'A'=65 'B'=66

# --- lazy pipeline: filter over range (iterator protocol) ---
s3 = 0
for x : filter(function(n) { return n % 2 == 0 }, range(10)) {
    s3 = s3 + x
}
assert(s3 == 20, "filter(range) sum mismatch: " + str(s3))

# --- lazy pipeline: map over range ---
s4 = 0
for x : map(function(n) { return n * 3 }, range(4)) {
    s4 = s4 + x
}
assert(s4 == 18, "map(range) sum mismatch: " + str(s4))

# --- lazy pipeline: chained filter+map ---
s5 = 0
for x : map(function(n) { return n + 1 }, filter(function(n) { return n % 2 == 0 }, range(6))) {
    s5 = s5 + x
}
# evens 0,2,4 -> +1 -> 1,3,5 -> sum 9
assert(s5 == 9, "chained pipeline sum mismatch: " + str(s5))

# --- break on the iterator path abandons remaining elements ---
hit = []
for x : filter(function(n) { return true }, range(100)) {
    hit.push(x)
    if x == 4 {
        break
    }
}
assert(hit.len == 5, "iterator break mismatch: " + str(hit.len))
assert(hit[4] == 4, "iterator break last element mismatch")

# --- continue on the iterator path advances the cursor ---
evens = []
for x : filter(function(n) { return true }, range(8)) {
    if x % 2 == 1 {
        continue
    }
    evens.push(x)
}
assert(evens.len == 4, "iterator continue mismatch: " + str(evens.len))
assert(evens[3] == 6, "iterator continue last element mismatch: " + str(evens[3]))

# --- element variable survives the loop with the last value (SPEC 5.2.2) ---
last = 0
for x : filter(function(n) { return true }, range(5)) {
    last = x
}
assert(last == 4, "last-element semantics mismatch: " + str(last))

# --- non-iterable rejects with RuntimeError ---
function ExpectNonIterable(thunk) {
    try {
        thunk()
        return "should_have_thrown"
    } catch e : RuntimeError {
        return "runtime_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c1 = co ExpectNonIterable(function() {
    r = ""
    for x : 42 {
        r = r + str(x)
    }
    return r
})
assert(c1.result == "runtime_error", "for x : 42 should throw RuntimeError, got: " + c1.result)

c2 = co ExpectNonIterable(function() {
    r = ""
    for x : true {
        r = r + str(x)
    }
    return r
})
assert(c2.result == "runtime_error", "for x : true should throw RuntimeError, got: " + c2.result)

<: "PASS"
