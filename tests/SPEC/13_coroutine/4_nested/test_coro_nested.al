#!al
# §13.4: Coroutine inside coroutine
function inner(n) {
  return n * 2
}
function outer(n) {
  c = co inner(n + 1)
  return c.result + inner(n)
}
assert(outer(10) == 42)
<: "PASS: §13.4 nested coroutine\n"
