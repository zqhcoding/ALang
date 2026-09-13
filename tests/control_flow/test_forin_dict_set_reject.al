#!al
# Positive pins: for-in over dict/set must raise the SPEC 5.2.2 TypeError
# (iterable forms are exactly list / string / bytes / iterator).

d = {"a": 1, "b": 2}
caught = false
try {
    for kv : d {
        print("unexpected dict element: " + str(kv))
    }
} catch e {
    caught = true
    assert(type(e).name == "TypeError", "dict for-in must raise TypeError, got " + type(e).name)
    assert(e.message == "for-in requires a list, string, bytes, or iterator, got: object",
           "dict for-in message, got: " + e.message)
}
assert(caught, "direct for-in over dict must raise")

s = {1, 2}
caught2 = false
try {
    for x : s {
        print("unexpected set element")
    }
} catch e {
    caught2 = true
    assert(type(e).name == "TypeError", "set for-in must raise TypeError, got " + type(e).name)
}
assert(caught2, "direct for-in over set must raise")

# empty dict/set behave the same (error, not silent zero iterations)
caught3 = false
try {
    for x : {} {
        print("unexpected element from empty dict")
    }
} catch e {
    caught3 = true
}
assert(caught3, "for-in over empty dict must still raise TypeError")

# the supported forms keep working as control
sum1 = 0
for c : "ab" {
    sum1 += 1
}
assert(sum1 == 2, "string iteration yields codepoints")
sum2 = 0
for b : bytes("xy") {
    sum2 += 1
}
assert(sum2 == 2, "bytes iteration yields bytes")

<: "PASS: dict/set for-in rejection"
