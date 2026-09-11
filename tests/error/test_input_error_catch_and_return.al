#!al
# Test: input parsing error at EOF (no stdin data -> the typed slot read
# raises the reserved EOFError). feedInput(void) closes the input stream.
try {
  feedInput(void)
  x = >:int
} catch e {
  <: %"e: {e}"
  assert(true)
  return
}
assert(false, 'invalid input for int type')
