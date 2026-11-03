#!al
# Traced-coverage guard for the dict-subscript trace family (JIT coverage).
#
# The exact dict_get_set inner shapes: int-keyed dict store (d[j] = j * 2)
# and load (sum = sum + d[j]) in hot loops. The .jitdump marker asserts both
# loops compile to traces - before the dict trace support, StoreSubscript was
# outside the loop whitelist and the load aborted on the dict entity (no
# listData). Value semantics live in the dual-mode locks
# (test_dict_subscript_equiv / test_dict_growth_equiv / test_dict_key_type_equiv).

function bench() {
  outer = 2000 : int
  grand = 0 : int
  o = 0 : int
  while o < outer {
    d = {}
    j = 0 : int
    while j < 20 {
      d[j] = j * 2
      j = j + 1
    }
    j = 0 : int
    while j < 20 {
      grand = grand + d[j]
      j = j + 1
    }
    o = o + 1
  }
  assert(grand == outer * 380, "per-window sum 0,2,..,38 = 380")
  <: "dict-trace-ok"
}
bench()
