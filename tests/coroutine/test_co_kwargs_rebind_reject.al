#!al
# Guard: a module-level function name reassigned before a co call must not
# be de-kwargs'd against the pre-reassignment signature - the kwargs are
# statically validated against a Code the runtime slot no longer matches,
# while the plain-call form accepts the same program via runtime dispatch.
# Reject with the same guiding error as the other non-resolvable callee
# shapes until co kwargs gain runtime-resolution parity.
function g(a) {
  return "module-g:" + str(a)
}
g = function(a, b) {
  return "rebound:" + str(a) + str(b)
}
h = co g(a=1, b=2)
print(h.result)
