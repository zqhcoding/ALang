#!al
# api_probe scope / cross-call retain / Call arg deep-copy / Spawn contracts.
# Exercises the T4a borrow-model entries the earlier probes do not cover:
# OpenScope/CloseScope batching and nesting, a string payload Retained
# across calls (readable past the handing call's sweep), Call reusing one
# string slot for two calls (the deep-copy contract), and Spawn's
# api-bearing completion callback.

import api_probe_mod as probe
import time

# 1. Scope batch: hand out many strings, close, module stays healthy
assert(probe.scopeBatch(64) == 1, "scopeBatch failed")
assert(probe.statusClean() == 7, "module unhealthy after CloseScope")

# 2. Nested scopes: inner close keeps the outer handout readable
assert(probe.scopeNested() == 1, "scopeNested failed")

# 3. Retained string across calls: the payload survives the handing call
marker = "retained-payload-check-12345"
assert(probe.retainStringCrossCall(marker) == 1, "retainStringCrossCall failed")
back = probe.readRetainedString()
assert(back == marker, "retained string payload lost across calls: got '" + back + "'")
assert(probe.releaseRetainedString() == 1, "releaseRetainedString failed")

# 4. Call twice with the same string slot (deep-copy contract)
lens = ["a"]
total = 0
fn = function(s) { return s.len }
same = probe.callSameStringTwice(fn, "hello-string-payload")
assert(same == 1, "callSameStringTwice contract broken: " + str(same))

# 5. Spawn: the child runs on the parallel scheduler; the completion
# CoroUnblocks the parked caller and the resume path returns the result.
# The wait also gives the child executor time under the single-executor
# form (a parked main hands the executor to the child).
double = function(n) { return n * 2 }
r = probe.spawnWait(double, 21)
assert(r == 42, "Spawn completion delivered " + str(r) + ", want 42")

# Module still healthy after everything
assert(probe.statusClean() == 7, "module unhealthy at the end")

<: "api probe scope/retain/call/spawn ok\n"
