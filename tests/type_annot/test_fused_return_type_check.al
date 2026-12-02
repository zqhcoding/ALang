#!al
# Guard: fused return paths (LoadLocalReturn from `return <local>` and
# BinaryAddReturn from `return a + b`) run the same return-type annotation
# check as the base return path - a value-returning annotated function must
# reject a value of the wrong type instead of returning it silently.

function Pick() {
  return 7
}

function AddPair() : int {
  a = Pick()
  b = Pick()
  return a + b
}
assert(AddPair() == 14, "annotated fused add-return returns the sum")

function BadAdd() : str {
  a = Pick()
  b = Pick()
  return a + b
}
addThrew = ""
try {
  BadAdd()
} catch e : TypeError {
  addThrew = "TypeError"
}
assert(addThrew == "TypeError", %"annotated fused add-return must reject the int value, threw {addThrew}")

function BadLocal() : str {
  x = Pick()
  return x
}
localThrew = ""
try {
  BadLocal()
} catch e : TypeError {
  localThrew = "TypeError"
}
assert(localThrew == "TypeError", %"annotated fused load-local-return must reject the int value, threw {localThrew}")

function GoodLocal() : int {
  x = Pick()
  return x
}
assert(GoodLocal() == 7, "annotated fused load-local-return passes the matching type through")

print("fused return type check guard complete")
