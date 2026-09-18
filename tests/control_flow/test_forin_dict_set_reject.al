#!al
# Pins: for-in iterable forms per SPEC 5.2.2/10.4.
# - dict iterates keys in insertion order (SPEC 10.4: "for k : d" yields
#   keys like keys()).
# - set direct iteration is still rejected (SPEC 5.2.2 closed form list;
#   iterate .members() or iter(s) explicitly).

d = {"a": 1, "b": 2}
acc = ""
for k : d {
    acc += k
}
assert(acc == "ab", "for k : d must iterate keys in insertion order, got " + acc)

# empty dict iterates zero times (same live-view shape as empty lists)
count = 0
for x : {} {
    count += 1
}
assert(count == 0, "for-in over an empty dict must iterate zero times")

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

<: "PASS: dict/set for-in contract"
