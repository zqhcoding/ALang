#!al
# Positive pins for the coroutine integration contract (SPEC 21.9 + 13.6):
#   - CoroBlock + posted-callback CoroUnblock yields and resumes the native
#     call; the resumed call returns its value into the coroutine
#   - a CoroBlock attempted inside a NESTED native call (an ALang callback
#     invoked through CallFunction that itself yields) is rejected by the VM
#     with a catchable RuntimeError -- nested native frames cannot park

import api_probe_mod as probe

# -- 1. yield/resume round trip inside a coroutine -----------------------------
function YieldTask() {
  return probe.yieldProbe()
}
handle = co YieldTask()
v = handle.result
assert(v == 777, %"yieldProbe must resume with its payload, got {v}")

# -- 2. nested yield is rejected -------------------------------------------------
function YieldNested() {
  return probe.callYielder(function() {
    return probe.yieldProbe()
  })
}
rejected = ""
try {
  nested = co YieldNested()
  nested.result
} catch e {
  rejected = type(e).name
}
assert(rejected == "RuntimeError",
       %"nested CoroBlock must raise a catchable RuntimeError, got {rejected}")

<: "PASS: coro yield integration"
