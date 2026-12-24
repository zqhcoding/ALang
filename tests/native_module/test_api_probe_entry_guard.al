#!al
# Guard: the generated module entry checks the api tables against the header
# the module was built from. The live api passes; every damaged copy is
# refused: a core struct one byte short, another version, a missing table
# pointer and a table one byte short.

import api_probe_mod

assert(api_probe_mod.abiReady(0) == 1, "the entry guard accepts the api of a matching VM")

for tamper : [1, 2, 3, 4] {
  verdict = api_probe_mod.abiReady(tamper)
  assert(verdict == 0, %"the entry guard refuses a damaged api (case {tamper}), got: {verdict}")
}

<: "PASS: the module entry guard accepts a matching VM and refuses a damaged api"
