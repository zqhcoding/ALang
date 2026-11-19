#!al
# Guard: runtime return-type checking rejects a mismatched return value
# InstReturnVal compares the runtime slot type against the
# declared return type (vm.cc InstReturnVal).
function f() : int {
  return "s"
}

f()
<: "unreachable"
