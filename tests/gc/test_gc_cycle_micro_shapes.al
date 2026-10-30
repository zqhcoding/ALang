#!al
# GC micro-shape cycle guard, distilled from the removed
# agent/blue_accept/probe_cycle_min.al scratch probe: object-keyed dict
# entries, set membership, and self-referencing dicts - the small-scale
# cycle shapes behind the collector regression family. If the collectors
# work, live memory returns to O(1) after the loop; if live grows with
# iterations, collection itself is broken (the run then busts or OOMs, and
# the in-loop size asserts catch shape corruption before that).
class Key {
  name = "k"
  back = void
}

i = 0
while i < 50000 {
  k = Key()
  d = {k: "v"}
  k.back = d
  assert(d.len == 1)

  k2 = Key()
  s = {k2, 2}
  k2.back = s
  assert(s.len == 2)

  m = {"a": 1}
  m["self"] = m
  assert(m.len == 2)
  i += 1
}
assert(i == 50000)
<: "done\n"
