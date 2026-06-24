#!al
# Test: input parsing error (no stdin available -> read fails)
try {
  feedInput("")
  x = >:int
} catch e {
  <: %"e: {e}"
  assert(true)
  return
}
assert(false, 'invalid input for int type')
