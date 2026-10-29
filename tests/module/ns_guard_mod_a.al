#!al
# ns_guard_mod_a.al -- chain root of the namespace-GC guard chain: binds the
# middle module (ns_guard_mod_b) and re-exports the transitive operations, so
# the guard test reaches the leaf module through a three-module import chain.

import ns_guard_mod_b as B

function Chain(n) {
  return B.ViaC(n)
}

function ChainTrack(key, value) {
  return B.Track(key, value)
}

function ChainLabel() {
  return B.Label()
}

function ChainCount() {
  return B.CCount()
}

function ChainWidget(label) {
  return B.NewWidget(label)
}
