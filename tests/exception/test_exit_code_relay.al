#!al
# Positive pins for the exit()-builtin / sys.exit() SystemExit contract
# (SPEC 18.10 sys.exit, 27.5.2 SystemExit):
#   - both throw a catchable SystemExit carrying the int `.code` attribute
#   - swallowing it (no rethrow) resumes normal flow; the process then exits 0
#   - the exception reports className "SystemExit" and the exact code value
# The relay-to-process-boundary shape (bare throw re-raising SystemExit so the
# process exits with the original code) is covered by
# tests/error/test_rethrow_preserves_exit_code.al.

import sys

# -- 1. exit() builtin: catchable, .code preserved
c1 = -1
try {
  exit(3)
} catch e : SystemExit {
  c1 = e.code
}
assert(c1 == 3, %"exit(3) must carry .code == 3, got {c1}")

# -- 2. sys.exit(): same contract through the module API
c2 = -1
try {
  sys.exit(7)
} catch e {
  assert(type(e).name == "SystemExit", %"sys.exit must throw SystemExit, got {type(e).name}")
  c2 = e.code
}
assert(c2 == 7, %"sys.exit(7) must carry .code == 7, got {c2}")

# -- 3. sys.exit() from inside a function propagates out to the caller's catch
c3 = -1
function Deeper() {
  sys.exit(11)
}
try {
  Deeper()
} catch e : SystemExit {
  c3 = e.code
}
assert(c3 == 11, %"sys.exit through a function frame must keep .code, got {c3}")

# -- 4. default code: sys.exit() with no argument exits with 0
c4 = -1
try {
  sys.exit()
} catch e : SystemExit {
  c4 = e.code
}
assert(c4 == 0, %"sys.exit() default code must be 0, got {c4}")

# -- 5. swallowing SystemExit resumes normal flow (process exits 0 at the end)
reached = false
try {
  exit(5)
} catch e : SystemExit {
  reached = true
}
assert(reached, "flow must resume after a swallowed SystemExit")

<: "PASS: SystemExit code relay"
