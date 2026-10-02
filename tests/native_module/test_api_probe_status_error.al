#!al
# Status-form native error reporting (SPEC 21.10): SetPendingError stores a
# pending failure instead of throwing a C++ exception across the module
# boundary; the VM raises the equivalent typed exception at the call
# boundary, inside its own frames. Pure-C or foreign-toolchain modules can
# report errors through this form.
#   - statusPlain -> nullptr type: plain RuntimeError shape (ThrowError parity)
#   - statusTyped -> "ProbeStatusError" type: typed catch matches by name/MRO
#   - statusClean -> no report: the per-invocation slot must not leak a stale
#     error from an earlier invocation on the same thread's api struct
# The returned value of a failing status-form call is discarded.

import api_probe_mod as probe

# 1. pending error with nullptr type: catchable plain RuntimeError.
r1 = ""
try {
  probe.statusPlain()
  r1 = "no-error?!"
} catch e {
  r1 = %"type={type(e).name} msg={e.message}"
}
assert(r1 == "type=RuntimeError msg=status plain failure",
       %"status nullptr-type report must raise a plain RuntimeError, got {r1}")

# 2. pending error with a type name: catchable via the typed filter.
r2 = ""
try {
  probe.statusTyped()
  r2 = "no-error?!"
} catch e : ProbeStatusError {
  r2 = %"typed msg={e.message}"
} catch e {
  r2 = "wrong-handler:" + type(e).name
}
assert(r2 == "typed msg=status typed failure",
       %"status typed report must match its type name, got {r2}")

# 3. the failing call's return value is discarded (never observed).
seen = ""
try {
  v = probe.statusTyped()
  seen = %"observed {v}"
} catch e : ProbeStatusError {
  seen = "caught"
}
assert(seen == "caught", "status-form return value must be discarded")

# 4. no stale leak: a clean invocation after failing ones returns normally.
r4 = probe.statusClean()
assert(r4 == 7, "clean call after pending errors: " + str(r4))
r5 = probe.statusClean()
assert(r5 == 7, "clean call twice: " + str(r5))

# 5. a status-form failure is catchable and the program continues (the
#    boundary raise behaves exactly like the throw form).
after = 0
try {
  probe.statusPlain()
} catch e {
  after = 1
}
assert(after == 1, "status failure must stay catchable")

print("PASS status-form errors")
