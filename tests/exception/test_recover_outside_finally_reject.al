# Pin: recover() outside a finally block is a COMPILE-TIME rejection
# (the panic-consumption semantics are only defined inside
# finally; a misplaced call must not silently return void and hide a
# programming error). This file must fail to compile with the guiding
# message, never run.
r = recover()
print("unreachable")
