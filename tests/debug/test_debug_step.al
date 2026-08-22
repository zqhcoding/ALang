# Test debug.step/next/continueExec - SPEC 12.3.12
import debug

# All step/next/continueExec return void

# step() returns void
r1 = debug.step()
assert(r1 == void)

# next() returns void
r2 = debug.next()
assert(r2 == void)

# continueExec() returns void
r3 = debug.continueExec()
assert(r3 == void)

# Multiple calls are safe
debug.step()
debug.step()
debug.next()
debug.next()
debug.continueExec()
debug.continueExec()

# Switching modes is allowed
debug.step()
debug.next()
debug.continueExec()
debug.step()

# All accept extra args (silently ignored)
r4 = debug.step(42)
assert(r4 == void)
r5 = debug.next("hello")
assert(r5 == void)
r6 = debug.continueExec([1, 2])
assert(r6 == void)

# Reset to continueExec for safety
debug.continueExec()

print("test_debug_step: PASS")
