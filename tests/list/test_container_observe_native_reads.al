#!al
import json
# Native read paths fire read events on tracked containers (issue 457
# acceptance): every built-in whose result depends on the container content
# or length notifies the read observer, whether the read happens through a
# VM instruction, a container method or a native built-in. The "#len" key
# marks a length dependency; element reads carry the element's index or key.
# A short-circuiting read (any/all) notifies only the elements it actually
# consumed.

events = []

function Observe(c) {
    c.observeRead(function(x, key) {
        events.push(key)
    })
    return c
}

function Reset() {
    events.clear()
}

function Count() {
    return events.len
}

function Keys() {
    out = []
    for k : events {
        out.push(str(k))
    }
    return out
}

c1 = Observe([3, 1, 2])
<: len(c1)
assert(Count() == 1, "len fires exactly one event, got " + str(Count()))
assert(Keys()[0] == "#len", "len event is keyed #len, got " + Keys()[0])

Reset()
<: c1.len
assert(Count() == 1, "the .len attribute fires one event")

Reset()
<: min(c1)
assert(Count() == 3, "min reads every element, got " + str(Count()))
Reset()
<: max(c1)
assert(Count() == 3, "max reads every element")
Reset()
<: sum(c1)
assert(Count() == 3, "sum reads every element")

Reset()
<: sorted(c1)
assert(Count() == 3, "sorted reads every element")
Reset()
<: list(c1)
assert(Count() == 1, "list(c) wraps the container as element 0: one event")

Reset()
<: repr(c1)
assert(Count() == 3, "repr renders every element")
Reset()
<: str(c1)
assert(Count() == 3, "str renders every element")

Reset()
t = 0
for v : reversed(c1) {
    t = t + v
}
assert(t == 6, "reversed consumes all elements in order")
assert(Count() == 3, "reversed consumption fires per element, got " + str(Count()))

Reset()
it = iter(c1)
v = void
seen = 0
while true {
    try {
        v = next(it)
    } catch e {
        break
    }
    seen = seen + 1
}
assert(seen == 3, "iter/next consumes three elements")
assert(Count() == 3, "next consumption fires per element, got " + str(Count()))

Reset()
t = 0
for v : iter(c1) {
    t = t + v
}
assert(t == 6, "for-in over iter(c) consumes all elements")
assert(Count() == 3, "for-in over an iterator fires per element")

# any short-circuits: it notifies only the elements it actually consumed.
ca = Observe([false, false, true])
Reset()
<: any(ca)
assert(Count() == 3, "any over an all-false prefix reads every element")

ct = Observe([true, false, false])
Reset()
<: any(ct)
assert(Count() == 1, "any short-circuits after the first true, got " + str(Count()))

cf = Observe([false, false, false])
Reset()
<: all(cf)
assert(Count() == 1, "all short-circuits after the first false")

# enumerate/zip/map/filter consume the source lazily; the source container
# fires the per-element events.
Reset()
t = 0
for p : enumerate(c1) {
    t = t + 1
}
assert(t == 3, "enumerate consumes three elements")
assert(Count() == 3, "enumerate consumption notifies the source, got " + str(Count()))

Reset()
t = 0
for p : zip(c1, c1) {
    t = t + 1
}
assert(t == 3, "zip consumes three pairs")
assert(Count() == 6, "zip notifies both sources, got " + str(Count()))

Reset()
t = 0
for p : map(function(x) { return x }, c1) {
    t = t + 1
}
assert(t == 3, "map consumes three elements")
assert(Count() == 3, "map consumption notifies the source")

Reset()
t = 0
for p : filter(function(x) { return true }, c1) {
    t = t + 1
}
assert(t == 3, "filter consumes three elements")
assert(Count() == 3, "filter consumption notifies the source")

# The concatenation reads both sides.
Reset()
r = c1 + [9]
assert(r.len == 4, "concatenation produces a four-element list")
assert(Count() == 3, "c + [x] reads the left side's elements, got " + str(Count()))

c2 = Observe([4, 5])
Reset()
r = c1 + c2
assert(Count() == 5, "list + list reads both sides, got " + str(Count()))

# Dict side: len fires the #len event; json encoding reads every entry.
d1 = Observe({"a": 1, "b": 2})
Reset()
<: len(d1)
assert(Count() == 1, "dict len fires one event")
assert(Keys()[0] == "#len", "dict len event is keyed #len")

Reset()
<: json.dumps(d1)
assert(Count() == 2, "json.dumps reads every entry, got " + str(Count()))
Reset()
<: str(d1)
assert(Count() == 2, "str reads every entry")
Reset()
<: repr(d1)
assert(Count() == 2, "repr reads every entry")

# Untracked containers stay silent: no observer registered, no events.
Reset()
u = [3, 1, 2]
<: len(u)
<: repr(u)
assert(events.len == 0, "events only fire on tracked containers")

# ---- residual native reads (beyond the acceptance table) ---------------------
# Slice syntax and the ~c reversed copy read every element.
Reset()
<: c1[0:2]
assert(Count() == 2, %"the slice syntax reads the sliced range, got {Count()}")
Reset()
rv = ~c1
assert(rv.len == 3, "~c reverses the list")
assert(Count() == 3, %"~c reads every element, got {Count()}")

# The list method forms of min/max/sum and the length-dependent reads.
Reset()
<: c1.min()
assert(Count() == 3, "list.min() reads every element")
Reset()
<: c1.max()
assert(Count() == 3, "list.max() reads every element")
Reset()
<: c1.sum()
assert(Count() == 3, "list.sum() reads every element")
Reset()
<: c1.empty()
assert(Count() == 1 && Keys()[0] == "#len", "list.empty() fires the #len event")
Reset()
<: bool(c1)
assert(Count() == 1 && Keys()[0] == "#len", "bool(list) fires the #len event")

# Dict bulk reads: copy/map/filter/reduce read every entry; slice reads each
# requested key (missing keys included); join reads every key; merge reads
# every entry of the source dict.
Reset()
<: d1.copy()
assert(Count() == 2, "dict.copy() reads every entry")
Reset()
<: d1.map(function(k, v) { return v })
assert(Count() == 2, "dict.map() reads every entry")
Reset()
<: d1.filter(function(k, v) { return true })
assert(Count() == 2, "dict.filter() reads every entry")
Reset()
<: d1.reduce(function(acc, k, v) { return acc }, 0)
assert(Count() == 2, "dict.reduce() reads every entry")
Reset()
<: d1.slice(["a", "zz"])
assert(Count() == 2, %"dict.slice() fires per requested key (missing too), got {Count()}")
Reset()
<: d1.join(",")
assert(Count() == 2, "dict.join() reads every key")

d2 = Observe({"x": 1, "y": 2})
dTarget = Observe({})
Reset()
<: dTarget.merge(d2)
assert(Count() == 2, "dict.merge() reads every entry of the source")

dEmpty = Observe({})
Reset()
<: dEmpty.empty()
assert(Count() == 1 && Keys()[0] == "#len", "dict.empty() fires the #len event")
Reset()
<: bool(dEmpty)
assert(Count() == 1 && Keys()[0] == "#len", "bool(dict) fires the #len event")

# Set bulk reads: copy/union/intersection/difference/toList/map/filter/join
# read every member; empty fires #len.
s1 = Observe({3, 1, 2})
s2 = Observe({2, 4})
Reset()
<: s1.copy()
assert(Count() == 3, "set.copy() reads every member")
Reset()
<: s1.union(s2)
assert(Count() == 5, %"set.union() reads both sides, got {Count()}")
Reset()
<: s1.intersection(s2)
assert(Count() == 6, %"set.intersection() reads both sides per member, got {Count()}")
Reset()
<: s1.difference(s2)
assert(Count() == 6, "set.difference() reads both sides per member")
Reset()
<: s1.toList()
assert(Count() == 3, "set.toList() reads every member")
Reset()
<: s1.map(function(m) { return m })
assert(Count() == 3, "set.map() reads every member")
Reset()
<: s1.filter(function(m) { return true })
assert(Count() == 3, "set.filter() reads every member")
Reset()
<: s1.join(",")
assert(Count() == 3, "set.join() reads every member")
Reset()
<: s1.empty()
assert(Count() == 1 && Keys()[0] == "#len", "set.empty() fires the #len event")
Reset()
<: bool(s1)
assert(Count() == 1 && Keys()[0] == "#len", "bool(set) fires the #len event")

<: "PASS container observe native reads"
