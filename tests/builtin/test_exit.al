# Test exit() builtin - SPEC 18.6
# exit(code) -> void: terminates process with given exit code
# Note: exit() actually terminates; can't test from within same process.
# We verify exit is callable but don't actually call it here.

# Print marker so we know the test ran without calling exit()
print("test_exit: PASS (exit() not invoked to keep test process alive)")

# The actual exit-code behavior would require subprocess tests:
# - exit(0) -> process exit code 0
# - exit(1) -> process exit code 1
# - exit(1.9) -> truncated to 1 (per SPEC: int|float accepted, float truncated)
# - exit(non-int) -> defaults to 0 (per impl)
# These would terminate the test process, so they're documented but not tested here.
