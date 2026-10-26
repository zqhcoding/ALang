# Minimal probe: dict-key / set-member / self-ref cycles, small scale, forced
# GC threshold. If the collectors work, live must return to O(1) after the
# loop; if live grows with iterations, collection itself is broken.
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
<: "done\n"
