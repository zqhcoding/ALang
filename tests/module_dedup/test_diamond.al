#!al
# Test: Diamond import pattern
#
# Scenario:
#   Main imports modules/consumer_a and modules/consumer_b
#   Both consumer_a and consumer_b import shared_state (by simple name)
#   shared_state has a counter, a list, and a dict
#
# Expected:
#   Mutations via consumer_a should be visible via consumer_b
#   All three see the SAME module instance

import modules/consumer_a
import modules/consumer_b

# Also import shared_state directly via path prefix
import modules/shared_state

# ============================================================
# Test 1: Counter increment via consumer_a visible from consumer_b
# ============================================================
assert(shared_state.GetCounter() == 0)
assert(consumer_a.ReadCounter() == 0)
assert(consumer_b.ReadCounter() == 0)

consumer_a.DoIncrement()
consumer_a.DoIncrement()

assert(shared_state.GetCounter() == 2)
assert(consumer_b.ReadCounter() == 2)
<: "Test1 PASS: counter increment via A visible from B and direct\n"

# ============================================================
# Test 2: Counter increment via consumer_b visible from consumer_a
# ============================================================
consumer_b.DoIncrement()

assert(shared_state.GetCounter() == 3)
assert(consumer_a.ReadCounter() == 3)
<: "Test2 PASS: counter increment via B visible from A and direct\n"

# ============================================================
# Test 3: List append via A visible from B
# ============================================================
consumer_a.DoAddItem("from-a-1")
consumer_a.DoAddItem("from-a-2")

assert(shared_state.GetItemsLen() == 2)
assert(consumer_b.ReadItemsLen() == 2)
<: "Test3 PASS: list append via A visible from B\n"

# ============================================================
# Test 4: List append via B visible from A
# ============================================================
consumer_b.DoAddItem("from-b-1")

assert(shared_state.GetItemsLen() == 3)
assert(consumer_a.ReadItemsLen() == 3)
<: "Test4 PASS: list append via B visible from A\n"

# ============================================================
# Test 5: Dict mutation via A visible from B
# ============================================================
consumer_a.DoSetConfig("akey", "aval")

assert(shared_state.GetConfigLen() == 1)
assert(consumer_b.ReadConfigLen() == 1)
<: "Test5 PASS: dict mutation via A visible from B\n"

# ============================================================
# Test 6: Dict mutation via B visible from A
# ============================================================
consumer_b.DoSetConfig("bkey", "bval")

assert(shared_state.GetConfigLen() == 2)
assert(consumer_a.ReadConfigLen() == 2)
<: "Test6 PASS: dict mutation via B visible from A\n"

# ============================================================
# Test 7: Verify all three see the same config dict content
# ============================================================
directConfig = shared_state.GetConfig()
bConfig = consumer_b.GetConfig()
assert(directConfig.len == 2)
assert(directConfig.len == bConfig.len)
if directConfig.len == 2 {
    assert(directConfig["akey"] == "aval")
    assert(directConfig["bkey"] == "bval")
    <: "Test7 PASS: all three see same config content\n"
} else {
    <: "Test7 FAIL: config content mismatch\n"
}

<: "=== Diamond import dedup tests all PASS ===\n"
