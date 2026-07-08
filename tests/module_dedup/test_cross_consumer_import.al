#!al
# Test: Two consumer modules where one imports the other, plus both import
# the same base class via different paths.
#
# Structure:
#   cross_base.al (shared Base class)
#   cross_a.al  → imports cross_base
#   subdir/cross_b.al → imports cross_base.Base (via "../") AND cross_a
#
# Main verifies class inheritance plus cross-consumer function calls.

import modules/subdir/cross_b

# Test 1: Class inheritance across dedup works
obj = cross_b.NewChildFromB()
assert(obj.childMethod() == "child_method")
<: "Test1 PASS: class inheritance across cross-consumer dedup works\n"

# Test 2: Cross-consumer function call works
cross_b.CallAIncrement()
cross_b.CallAIncrement()
assert(cross_b.ReadA_SharedVal() == "")
cross_b.CallAIncrement()
<: "Test2 PASS: cross-consumer function calls work\n"

<: "=== Cross-consumer import dedup tests all PASS ===\n"
