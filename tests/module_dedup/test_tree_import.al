#!al
# Test: Tree import pattern — multiple sibling modules all importing the same
# shared module by simple name, while the main imports it by path prefix.
#
# This verifies that our file-path dedup works when the compiler encounters
# many different sub-modules importing the same module.

import modules/shared_state
import modules/consumer_a
import modules/consumer_b
import modules/alias_caller

# ============================================================
# Test 1: All start from zero
# ============================================================
assert(shared_state.GetCounter() == 0)
assert(consumer_a.ReadCounter() == 0)
assert(consumer_b.ReadCounter() == 0)
assert(alias_caller.ReadCounter() == 0)
<: "Test1 PASS: all start from zero\n"

# ============================================================
# Test 2: Each consumer can increment — all see the total
# ============================================================
consumer_a.DoIncrement()
consumer_b.DoIncrement()
alias_caller.IncrementCounter()

assert(shared_state.GetCounter() == 3)
assert(consumer_a.ReadCounter() == 3)
assert(consumer_b.ReadCounter() == 3)
assert(alias_caller.ReadCounter() == 3)
<: "Test2 PASS: each consumer increments, all see total=3\n"

# ============================================================
# Test 3: List appends from all consumers
# ============================================================
consumer_a.DoAddItem("a-item")
consumer_b.DoAddItem("b-item")
alias_caller.AddItem("alias-item")

assert(shared_state.GetItemsLen() == 3)
assert(consumer_a.ReadItemsLen() == 3)
assert(consumer_b.ReadItemsLen() == 3)
assert(alias_caller.ReadItemsLen() == 3)
<: "Test3 PASS: list appends from all consumers visible everywhere\n"

# ============================================================
# Test 4: Dict mutations from all consumers
# ============================================================
consumer_a.DoSetConfig("k1", "v1")
consumer_b.DoSetConfig("k2", "v2")
alias_caller.DoSetConfig("k3", "v3")

assert(shared_state.GetConfigLen() == 3)
assert(consumer_a.ReadConfigLen() == 3)
assert(consumer_b.ReadConfigLen() == 3)
assert(alias_caller.ReadConfigLen() == 3)
<: "Test4 PASS: dict mutations from all consumers visible everywhere\n"

# ============================================================
# Test 5: All operations together — verify correct totals
# ============================================================
assert(shared_state.GetCounter() == 3)
assert(shared_state.GetItemsLen() == 3)
assert(shared_state.GetConfigLen() == 3)
<: "Test5 PASS: final state consistent across all operations\n"

<: "=== Tree import dedup tests all PASS ===\n"
