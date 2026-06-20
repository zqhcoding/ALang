#!al
# §13.5: Coroutines sharing a module-level variable with extern
# TODO: mismatch — spec §13.5 shows modifying module-level variable inside
# coroutine function without extern, but implementation creates local shadow.
# With extern, out-of-scope error occurs for coroutine-executed functions.
# Test attempts to mirror spec semantics.
counter = 0
function inc(n) {
  extern counter
  i = 0
  while i < n {
    counter = counter + 1
    i = i + 1
  }
}
c1 = co inc(100)
c2 = co inc(200)
c1.result
c2.result
<: counter
assert(counter == 300)
<: "PASS: §13.5 coroutine shared state\n"
