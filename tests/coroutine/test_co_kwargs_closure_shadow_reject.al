#!al
# Guard: keyword arguments in a co call resolve only against the
# module-level function of that name. When the name resolves through the
# scope chain to an enclosing function's local binding (a closure capture
# shadowing the module symbol), the static de-kwargs validates against the
# wrong signature while InstCo starts the captured slot - reject the shape
# at compile time with a guiding error instead of misbinding silently.
function g(a) {
  return "module-g:" + str(a)
}

function outer() {
  g = function(x) {
    return "outer-g:" + str(x)
  }
  function inner() {
    h = co g(a=1)
    return h.result
  }
  return inner().result
}
print(outer())
