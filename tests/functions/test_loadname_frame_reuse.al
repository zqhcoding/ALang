# Regression guard: LoadName resolution must follow the current call frame.
#
# Two defects combined here:
#
# 1. Compiler: `obj.attr = value` marks the attr name via MarkClassAttrRef.
#    IsOuterScopeSymbol then treated a same-named LOCAL/PARAM as an outer
#    symbol, so every later bare read of that name compiled to Inst_LoadName
#    (dynamic name lookup) instead of Inst_LoadLocal.
#
# 2. VM: InstLoadName's inline cache is keyed by (code, pc) but stored the
#    resolved slot as a frame-stack ARRAY position. Frames are recycled at the
#    same array index across calls, so a cache entry recorded while the
#    function ran deep in the call chain kept reading a stale, inactive
#    frame's vars on a later shallower call. The only hit validation was the
#    slot's type tag (int/float/bool/string), so any stale int or string
#    leaked through as the variable's value.
#
# Observable bug: calling the same function first deep, then shallow, made
# bare-name reads (comparisons, f-string interpolations) inside it report the
# previous call's values. tests/sys/test_sys_frame_logging_fstring.al is the
# end-to-end manifestation: a stale log-message string leaked into a local
# slot read and inverted overlay z-ordering.
#
# Fix contract: a real local/param of the current scope always compiles to
# Inst_LoadLocal, and the VM cache must pin the exact frame activation
# (per-frame stamp assigned at PushFrame). A recycled or inactive frame at
# the cached index must miss and re-resolve through the normal name lookup.

class Elem {
    z = 0
    name = ""
}

function AssertIntSeq(got, want) {
    assert(len(got) == len(want))
    for i : range(len(got)) {
        assert(got[i] == want[i])
    }
    return void
}

function ZSeq(items) {
    out = []
    for e : items {
        out.append(e.z)
    }
    return out
}

class Holder {
    items = []

    function Add(w, z) {
        e = Elem()
        e.z = z
        pos = 0
        while pos < len(this.items) && this.items[pos].z < z {
            pos += 1
        }
        this.items.insert(pos, e)
        return void
    }
}

function Tag(o, name) {
    o.name = name
    s = %"tag={name}"
    return s
}

function TagMid(o, s) {
    return Tag(o, s)
}

function TagDeep(o, s) {
    return TagMid(o, s)
}

function AddMid(h, w, z) {
    return h.Add(w, z)
}

function AddDeep(h, w, z) {
    return AddMid(h, w, z)
}

# Phase 1: populate the LoadName caches while the functions run DEEP.
a = Elem()
a.z = 10
h1 = Holder()
h1.items.append(a)
r1 = TagDeep(a, "deep")
assert(r1 == "tag=deep")
AddDeep(h1, "w1", 20)
AssertIntSeq(ZSeq(h1.items), [10, 20])

# Phase 2: shallow calls with different values. A poisoned cache reads the
# old deep frame's vars: Tag would return "tag=deep" and Add's position
# comparison would use the stale z, inserting the new element before it.
b = Elem()
b.z = 999
r2 = Tag(b, "shallow")
assert(r2 == "tag=shallow")

h2 = Holder()
h2.items.append(a)
AddMid(h2, "w2", 5)
AssertIntSeq(ZSeq(h2.items), [5, 10])

# Phase 3: shallow calls again; a stale entry keeps returning old values.
r3 = Tag(b, "third")
assert(r3 == "tag=third")
AddMid(h2, "w3", 7)
AssertIntSeq(ZSeq(h2.items), [5, 7, 10])

print("PASS: LoadName reads follow the current call frame")
