#!al
# Companion of the strict return-annotation guard: genuine container values
# still satisfy their container annotations, and the void annotation stays
# unconstrained.
class P {
}

function listOf() : list {
  return [1, 2]
}

function setOf() : set {
  return {1}
}

function dictOf() : dict {
  return {"a": 1}
}

function anything() : void {
  return P()
}

assert(listOf().len == 2)
assert(setOf().len == 1)
assert(dictOf()["a"] == 1)
assert(anything() != void)
<: "ret annot ok"
