# Issue 8 Developer Fix Handoff

- Status: fixed, pending blue-team acceptance
- Fixes: preserve x86 `idiv` implicit registers, finish fallback skip on optimized returns, decode raw Slot results,
  type global loads correctly, and reject unsupported built-in method fallback traces.
- New guards: `test_runtime_method_once.al` and `test_runtime_global_method.al`.
- Evidence: Linux release and Windows ASan JIT suites passed; Linux benchmark outputs all match C.

Blue team should independently rerun the original and new guards before renaming this file to `_resolved.md`.
