#!al
# Guard: keyword arguments in a co call resolve only against the
# module-level function of that name. When the name resolves to a local
# binding at runtime (a parameter or local shadowing the module symbol),
# the static de-kwargs validates against the wrong signature and spawns a
# different callee than the one whose parameters were checked - reject the
# shape at compile time with a guiding error instead of misbinding.
function g(a) {
  return "module-g:" + str(a)
}

function wrap(g) {
  h = co g(a=1)
  return h.result
}
print(wrap(function(x) {
  return "shadow:" + str(x)
}))
