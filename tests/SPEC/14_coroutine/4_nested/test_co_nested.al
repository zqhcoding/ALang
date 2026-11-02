#!al
# SPEC 14.4: Coroutine inside coroutine (nested co)
function Inner(n) {
  return n * 2
}
function Outer(n) {
  c = co Inner(n + 1)
  return c.result + Inner(n)
}
c = co Outer(10)
assert(c.result == 42)
<: "PASS: §14.4 nested coroutine\n"
