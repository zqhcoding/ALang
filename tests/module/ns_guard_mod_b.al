#!al
# ns_guard_mod_b.al -- middle module of the namespace-GC guard chain: binds
# the leaf module (ns_guard_mod_c) and re-exports stateful operations, so the
# guard test can exercise a two-hop transitive import chain.

import ns_guard_mod_c as C

function ViaC(n) {
  return C.Bump(n)
}

function Track(key, value) {
  return C.Record(key, value)
}

function Label() {
  return C.Describe()
}

function CCount() {
  return C.Count
}

function NewWidget(label) {
  return C.Widget().Set(label)
}

function CCount() {
  return C.Count
}

function CItemsLen() {
  return len(C.Items)
}

function CNote(key) {
  return C.Notes[key]
}

function NewBound() {
  return C.MakeBound()
}
