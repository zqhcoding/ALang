#!al
# Guard: native-module argument delivery from a class METHOD frame.
#
# Contract: a native call's positional arguments map 1:1 onto the LangSlot
# array the native receives -- same count, same order -- regardless of the
# call site's frame kind (top level, plain function, or class method).
# Nothing in the module-API protocol authorizes truncation or reordering
# by frame kind.
#
# History: an earlier revision of this guard drove sumArgs(1..14, 99) from
# a method frame and asserted sum==120 -- an expectation copied from the
# top-level sumArgs(1..15) call. The written args (1..14, 99) map 1:1 to
# sum=204 (105+99), and the VM was verified correct at both layers: the
# compiled call operands carry the full written arg count, and the
# VM-boundary native-call log reports argc=15/14/15 for the top-level,
# Call14, and Call15 sites. The reported "argc=14 with arg[0] overwritten"
# shape is impossible against that evidence: any truncation or slot
# overwrite changes the delivered multiset sum, while 204 is exactly the
# 1:1 sum of the written args. This revision asserts the corrected
# expectation. Defect record:
# reviews/issues/issue_311_native_method_frame_args_misdiagnosis_20261123.md
#
# Argument ORDER is pinned, not just the value multiset: weightedSumArgs
# reports the sum of (1-based position * int value), which any swap, shift,
# or overwrite of the delivered order changes while a plain sum would not.
# The matrix covers 14/15/16/20/32 positional args across method frames and
# top level, with a trailing literal-int shape and a trailing class
# attribute (bool false -- contributes 0 to the weighted sum, is reported
# only through argc).

import api_probe_mod as probe

function LinearSum(n) {
  s = 0
  i = 1
  while i <= n {
    s += i
    i += 1
  }
  return s
}

function SquareSum(n) {
  s = 0
  i = 1
  while i <= n {
    s += i * i
    i += 1
  }
  return s
}

# --- top-level controls: the call shapes that were passing all along ---
r = probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
assert(r["argc"] == 15, %"top-level 15-arg call must deliver argc=15, got {r['argc']}")
assert(r["sum"] == 120, %"top-level sum must be 120 (1+..+15), got {r['sum']}")

expTop = SquareSum(15)
w = probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
assert(w["argc"] == 15, %"top-level weighted call must deliver argc=15, got {w['argc']}")
assert(w["wsum"] == expTop, %"top-level weighted sum must be {expTop} (k*k at position k), got {w['wsum']}")

class FrameProbe {
    _flag = false

    function Call14() {
        # control: the 14-arg call delivered fine before the 15th was added
        return probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14)
    }

    function Call15Sum() {
        # the exact call shape of the misdiagnosed case, plain sum retained
        return probe.sumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 99)
    }

    function Call15() {
        # order-pinned 15-arg call: values 1..14 then the marker 99
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 99)
    }

    function Call15WithAttr() {
        # the AUI call-site shape: a trailing class attribute as the 15th arg
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, this._flag)
    }

    function Call16() {
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 99)
    }

    function Call20() {
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 99)
    }

    function Call32() {
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 99)
    }

    function Call32WithAttr() {
        return probe.weightedSumArgs(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, this._flag)
    }
}

p = FrameProbe()

c14 = p.Call14()
assert(c14["argc"] == 14, %"control 14-arg method call must deliver argc=14, got {c14['argc']}")

c15s = p.Call15Sum()
exp15Sum = LinearSum(14) + 99
assert(c15s["argc"] == 15, %"method-frame 15-arg sumArgs call must deliver argc=15, got {c15s['argc']}")
assert(c15s["sum"] == exp15Sum, %"method-frame sumArgs must map 1:1 (1+..+14+99 = {exp15Sum}), got {c15s['sum']}")

c15 = p.Call15()
exp15 = SquareSum(14) + 15 * 99
assert(c15["argc"] == 15, %"method-frame 15-arg call must deliver argc=15, got {c15['argc']}")
assert(c15["wsum"] == exp15, %"method-frame args must map 1:1 in order (weighted {exp15}), got {c15['wsum']}")

c15a = p.Call15WithAttr()
exp15a = SquareSum(14)
assert(c15a["argc"] == 15, %"method-frame 15-arg call with a trailing attribute must deliver argc=15, got {c15a['argc']}")
assert(c15a["wsum"] == exp15a, %"trailing false attribute must contribute 0 (weighted {exp15a}), got {c15a['wsum']}")

c16 = p.Call16()
exp16 = SquareSum(15) + 16 * 99
assert(c16["argc"] == 16, %"method-frame 16-arg call must deliver argc=16, got {c16['argc']}")
assert(c16["wsum"] == exp16, %"method-frame 16-arg call must map 1:1 in order (weighted {exp16}), got {c16['wsum']}")

c20 = p.Call20()
exp20 = SquareSum(19) + 20 * 99
assert(c20["argc"] == 20, %"method-frame 20-arg call must deliver argc=20, got {c20['argc']}")
assert(c20["wsum"] == exp20, %"method-frame 20-arg call must map 1:1 in order (weighted {exp20}), got {c20['wsum']}")

c32 = p.Call32()
exp32 = SquareSum(31) + 32 * 99
assert(c32["argc"] == 32, %"method-frame 32-arg call must deliver argc=32, got {c32['argc']}")
assert(c32["wsum"] == exp32, %"method-frame 32-arg call must map 1:1 in order (weighted {exp32}), got {c32['wsum']}")

c32a = p.Call32WithAttr()
exp32a = SquareSum(31)
assert(c32a["argc"] == 32, %"method-frame 32-arg call with a trailing attribute must deliver argc=32, got {c32a['argc']}")
assert(c32a["wsum"] == exp32a, %"32-arg trailing false attribute must contribute 0 (weighted {exp32a}), got {c32a['wsum']}")

<: "PASS: method-frame native-call arg delivery pinned (14/15/16/20/32 args, order-pinned)"
