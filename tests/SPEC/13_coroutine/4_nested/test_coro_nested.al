#!al
# §13.4: Coroutine inside coroutine
function Inner(n) {
  return n * 2
}
function Outer(n) {
  c = co Inner(n + 1)
  return c.result + Inner(n)
}
assert(Outer(10) == 42)
<: "PASS: §13.4 nested coroutine\n"
