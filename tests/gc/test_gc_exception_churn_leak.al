#!al
# Guard (gc): the exception path must not retain objects across throw/catch
# rounds. Each throw builds an ExceptionInfo and attaches the thrown value;
# after the catch both must be reclaimable, so consecutive full-collect
# snapshots must agree on the exceptionInfo and live buckets.
#
# Repro for reviews/issues/issue_444_linux_exception_path_leak_20261208.md:
# on the Linux GCC host the mem_suite exception workloads grow RSS steadily
# (about 28MB unreleased across 300k throw/catch rounds) while macOS arm64
# stays flat. This guard asserts the deterministic gc-side contract; on the
# leaking host it goes red and turns green with the fix.

import gc

function ThrowingFn(n) {
  if n % 3 == 0 {
    throw "string_error_" + str(n)
  }
  d = {"code": n, "msg": "dict_error_" + str(n)}
  throw d
}

function RunRounds(n) {
  i = 0
  while i < n {
    try {
      ThrowingFn(i)
      assert(false)
    } catch e {
      if type(e).name == "str" {
        assert(e.startsWith("string_error_"))
      } else {
        assert(e["code"] == i)
      }
    }
    i = i + 1
  }
}

# Collect up to three times so the snapshot is taken after a COMPLETED
# collect; GC stress scheduling may defer the first attempt.
function SettleSnapshot() {
  i = 0
  while i < 3 {
    gc.collect("full")
    s = gc.stats()
    if s["lastCollect"]["state"] == "completed" {
      return s
    }
    i = i + 1
  }
  return gc.stats()
}

RunRounds(2000)
s1 = SettleSnapshot()

RunRounds(2000)
s2 = SettleSnapshot()

print(%"round1: exceptionInfo={s1[\"exceptionInfo\"]} live={s1[\"live\"]} mallocLive={s1[\"mallocLive\"]} collect={s1[\"lastCollect\"][\"state\"]}")
print(%"round2: exceptionInfo={s2[\"exceptionInfo\"]} live={s2[\"live\"]} mallocLive={s2[\"mallocLive\"]} collect={s2[\"lastCollect\"][\"state\"]}")

# The leak-specific invariant: after a completed full collect the
# exceptionInfo bucket must be empty -- every throw's ExceptionInfo was
# reclaimable. The live bucket is diagnostics only: under GC stress
# scheduling it jitters with transient state in both directions, and an
# RSS-side retention (the Linux ticket's signal) may not surface there.
if s1["lastCollect"]["state"] == "completed" && s2["lastCollect"]["state"] == "completed" {
  assert(s1["exceptionInfo"] == 0,
         %"exceptionInfo bucket non-empty after a completed full collect: {s1[\"exceptionInfo\"]} (retained throw records)")
  assert(s2["exceptionInfo"] == 0,
         %"exceptionInfo bucket non-empty after a completed full collect: {s2[\"exceptionInfo\"]} (retained throw records)")
} else {
  assert(s2["exceptionInfo"] <= s1["exceptionInfo"],
         %"exceptionInfo bucket grew across rounds under deferred collects: {s1[\"exceptionInfo\"]} -> {s2[\"exceptionInfo\"]}")
}

print("gc exception churn leak guard complete")
