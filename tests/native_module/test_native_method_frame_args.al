#!al
# Repro: a native-module call with 15 positional arguments made from a
# class METHOD frame delivers only 14 args to the native function -- the
# 15th argument is dropped. The same call shape from the script top level
# delivers all 15.
#
# Intended: the argument count delivered to a native function matches the
# written argument count regardless of the call site's frame kind (top
# level, plain function, or class method). SPEC: the native-call argument
# protocol (module API 21.x) -- the caller's positional args map 1:1 onto
# the LangSlot array the native receives; nothing in the spec authorizes
# truncation by frame kind.
#
# Observed: aui_bigfile.scanLineIndex grew from 14 to 15 positional args;
# the call site inside a LargeDoc method began failing the native arity
# guard with "requires (bytes, 13 ints, strict)". A minimal probe against
# api_probe_mod.sumArgs pins the shape: from a class method with 15
# written args the native receives argc=14 AND the first slot holds the
# 15th argument's value (sumArgs(1..14, 99) reports sum=204 = 99 + 2 + ..
# + 14: arg[0] was overwritten by arg[14]) -- a slot-overwrite plus an
# undercounted argc. The top-level call delivers argc=15 correctly.
#
# Expected: both call sites deliver argc=15 with the written 1:1 mapping.

import api_probe_mod as probe

r = probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
assert(r["argc"] == 15, %"top-level 15-arg call must deliver argc=15, got {r['argc']}")
assert(r["sum"] == 120, %"top-level sum must be 120, got {r['sum']}")

class FrameProbe {
    _flag = false

    function Call15() {
        # one positional argument per slot, values distinguishable
        return probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 99)
    }

    function Call15WithAttr() {
        # the trailing arg rides an attribute load (the AUI call-site
        # shape: a trailing class attribute as the 15th arg)
        return probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, this._flag)
    }

    function Call14() {
        # control: the 14-arg call delivered fine before the 15th was added
        return probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14)
    }
}

p = FrameProbe()

c14 = p.Call14()
assert(c14["argc"] == 14, %"control 14-arg method call must deliver argc=14, got {c14['argc']}")

c15 = p.Call15()
assert(c15["argc"] == 15, %"method-frame 15-arg call must deliver argc=15, got {c15['argc']}")
assert(c15["sum"] == 120, %"method-frame args must map 1:1 (sum 120), got {c15['sum']} -- a short argc with arg[0] overwritten by the last written arg is the observed defect shape")

c15a = p.Call15WithAttr()
assert(c15a["argc"] == 15, %"method-frame 15-arg call with a trailing attribute must deliver argc=15, got {c15a['argc']}")

<: "PASS: method-frame native-call arg delivery pinned"
