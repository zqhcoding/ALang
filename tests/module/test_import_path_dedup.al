#!al
# Bug reproduction: module deduplication fails for class instances
# when the same physical .al file is imported from different relative paths.
#
# This simulates the real lamed scenario:
# - commands.al (in agent/) imports "mode"
# - tools.al (in tools/) imports "agent/mode"
# Both point to the same physical file but use different path strings,
# so runtime creates separate module instances.
#
# In this test:
# - Main script imports "modules/dedup/counter" (from tests/module/)
# - caller.al imports "dedup/counter" (from tests/module/modules/)
# Both resolve to tests/module/modules/dedup/counter.al but use
# different path strings.

import modules/dedup/counter
import modules/dedup/caller

# Test 1: Direct call — should work
counter.IncCount()
counter.IncCount()
directCount = counter.GetCount()
<: %"Test1: direct counter.GetCount() = {directCount}  (expected: 2)\n"
assert(directCount == 2)

# Test 2: Cross-module call via caller — BUG AREA
caller.IncViaCaller()
caller.IncViaCaller()
caller.IncViaCaller()

totalCount = counter.GetCount()
callerCount = caller.GetViaCaller()
<: %"Test2: counter.GetCount() = {totalCount}  (expected: 5 if dedup works)\n"
<: %"       caller.GetViaCaller() = {callerCount}  (expected: 5 if dedup works)\n"

if totalCount == 5 {
    <: "PASS: cross-module dedup works — state shared across paths\n"
} else {
    <: "FAIL: cross-module dedup broken — different paths create separate instances\n"
    <: %"BUG: caller sees count={callerCount}, main sees count={totalCount}\n"
    <: "      Same physical file (dedup/counter.al) imported via different paths\n"
    <: "      should share ONE module instance (per spec 12.1.7).\n"
    assert(false, 'cross-module dedup broken')
}
