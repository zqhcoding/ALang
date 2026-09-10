#!al
# Guard: runtime return-type checking rejects a mismatched return value
# (SPEC §3.3.5). InstReturnVal compares the runtime slot type against the
# declared return type (vm.cc InstReturnVal).
function f() : int {
  return "s"
}

f()
<: "unreachable"
