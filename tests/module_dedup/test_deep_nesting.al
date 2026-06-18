#!al
# Test: Deep import chain with nested directories
#
# Chain:
#   Main -> modules/deep/top -> level1/middle -> level2/level2/bottom
#
# All modules share the same bottom state. Mutations at any level
# should be visible at all levels.

import modules/deep/top

# ============================================================
# Test 1: Write via deep chain, verify size
# ============================================================
top.Write("first")
top.Write("second")
top.Write("third")
assert(top.Size() == 3)
<: "Test1 PASS: write 3 items via deep chain\n"

# ============================================================
# Test 2: Read via deep chain (LIFO stack behavior)
# ============================================================
val = top.Read()
assert(val == "third")
assert(top.Size() == 2)
<: "Test2 PASS: pop from deep chain, size decreased\n"

# ============================================================
# Test 3: Write more, verify accumulation
# ============================================================
top.Write("fourth")
top.Write("fifth")
assert(top.Size() == 4)
<: "Test3 PASS: write more via deep chain, accumulation correct\n"

# ============================================================
# Test 4: Read all remaining
# ============================================================
assert(top.Read() == "fifth")
assert(top.Read() == "fourth")
assert(top.Read() == "second")
assert(top.Read() == "first")
assert(top.Size() == 0)
<: "Test4 PASS: full drain via deep chain, all values correct in order\n"

# ============================================================
# Test 5: Write after drain
# ============================================================
top.Write("after-drain")
assert(top.Size() == 1)
result = top.Read()
assert(result == "after-drain")
assert(top.Size() == 0)
<: "Test5 PASS: write after drain works correctly\n"

<: "=== Deep nesting import dedup tests all PASS ===\n"
