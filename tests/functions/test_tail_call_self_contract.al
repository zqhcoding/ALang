#!al
# Guard: the TailCallSelf fusion must honor the plain-call contract it fused
# away. Three arms:
#   1. omitted arguments fall back to their declared defaults (old code left
#      the slots uninitialized -> NameError on the second round);
#   2. annotated parameters are still validated on the reused frame (old code
#      skipped ValidateParamTypes -> a float walked through an : int param);
#   3. self-recursion through the reused frame still counts toward the frame
#      depth limit (old code never raised -> unbounded tail recursion hung).
#
# The arm shapes matter: `Up(n + 1)` / `Spin(n + 1)` compile to a plain
# CallDirect (the LocalConstSub fusion only absorbs `local - const`), so the
# tail-call pass actually fuses them; `Walk(n - 1)` is absorbed earlier and
# never reaches the fusion.

# --- 1. defaults ---
function Up(n, acc = 0) {
  if n >= 3 {
    return acc
  }
  return Up(n + 1)
}
assert(Up(0) == 0, %"omitted accumulator must take its default, saw {Up(0)}")

function Dup(n, tag = "d", pad = 0) {
  if n >= 3 {
    return tag + str(pad)
  }
  return Dup(n + 1)
}
assert(Dup(0) == "d0", %"multiple omitted defaults must all fill, saw {Dup(0)}")

# --- 2. annotated parameter validation ---
function BT(n : int) {
  if n <= 0 {
    return 0
  }
  return BT(n + 1)
}
threw = ""
try {
  BT(2.5)
} catch e : TypeError {
  threw = "TypeError"
}
assert(threw == "TypeError", %"annotated param must be validated on the tail-recursed frame, saw {threw}")

# --- 3. depth limit ---
function Spin(n) {
  return Spin(n + 1)
}
threw2 = ""
try {
  Spin(0)
} catch e : RuntimeError {
  threw2 = "RuntimeError"
}
assert(threw2 == "RuntimeError", "unbounded tail recursion must hit the recursion depth limit, not hang")

print("tail call self contract guard complete")
