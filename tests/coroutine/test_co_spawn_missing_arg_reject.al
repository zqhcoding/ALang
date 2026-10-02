#!al
# Guard: a co spawn must arity-check the callee at the spawn site the way
# a plain call does. Supplying fewer arguments than the callee's parameters
# currently leaves the missing parameters uninitialized and the fault only
# surfaces later as "variable used before initialization" from the callee
# body - the spawn site must report the missing argument instead.
function f(a, b) {
  return str(a) + str(b)
}
function drive(fn) {
  h = co fn(1)
  return h.result
}
print(drive(f))
