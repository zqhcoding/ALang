#!al
# Test: Same module imported via three different relative paths
#
# Scenarios:
#   1. Main imports "modules/triple_shared"  (simple path)
#   2. Consumer X (in modules/) imports "triple_shared"  (simple name, resolved relative to module dir)
#   3. Consumer Y (in modules/subdir/) imports "../triple_shared"  (parent-relative path)
#
# All three should resolve to the same module instance.

import modules/triple_shared
import modules/triple_consumer_x
import modules/subdir/triple_consumer_y

# Test 1: Direct state sharing — X and Y see same state
triple_shared.Reset()
assert(triple_shared.GetVal() == 0)
assert(triple_consumer_x.ReadVal() == 0)
assert(triple_consumer_y.FetchVal() == 0)
<: "Test1 PASS: all three start at zero\n"

# Test 2: Increment via main, verify via X and Y
triple_shared.Inc()
assert(triple_shared.GetVal() == 1)
assert(triple_consumer_x.ReadVal() == 1)
assert(triple_consumer_y.FetchVal() == 1)
<: "Test2 PASS: inc via main visible from X and Y\n"

# Test 3: Increment via X, verify via main and Y
triple_consumer_x.DoInc()
triple_consumer_x.DoInc()
assert(triple_shared.GetVal() == 3)
assert(triple_consumer_y.FetchVal() == 3)
<: "Test3 PASS: inc via X visible from main and Y\n"

# Test 4: Increment via Y, verify via main and X
triple_consumer_y.DoInc()
assert(triple_shared.GetVal() == 4)
assert(triple_consumer_x.ReadVal() == 4)
<: "Test4 PASS: inc via Y visible from main and X\n"

# Test 5: Class from triple_shared works via all paths
inst = triple_shared.MakeObj()
assert(inst.identify() == "triple_shared")
<: "Test5 PASS: class instantiation works from direct import\n"

<: "=== Triple-path dedup tests all PASS ===\n"
