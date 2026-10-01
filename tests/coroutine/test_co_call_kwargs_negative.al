#!al
# Guard: keyword arguments in a co call resolve only for a module-level
# function callee. Every other shape (method call, intrinsic wrapper,
# unknown name) is rejected at compile time with a guiding error, and the
# function shape runs the same de-kwargs validation as plain calls
# (duplicate provision fails the build here).
function Double(v) {
  return v * 2
}

h = co Double(v = 21, v = 22)
