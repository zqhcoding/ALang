#!al
# Test: Same physical file imported under different names (path alias)
#
# Scenario:
#   Main imports 'modules/shared_state'
#   Sub-module 'alias_caller' imports 'shared_state' (no prefix)
#   Both resolve to the same file 'modules/shared_state.al'
#
# Expected:
#   Both imports share ONE module instance
#   Mutations via alias_caller visible from direct path

import modules/shared_state
import modules/alias_caller

# ============================================================
# Test 1: Direct increment, verify from alias
# ============================================================
shared_state.IncrementCounter()
assert(alias_caller.ReadCounter() == 1)
<: "Test1 PASS: direct increment visible from alias import\n"

# ============================================================
# Test 2: Increment via alias, verify from direct
# ============================================================
alias_caller.IncrementCounter()
assert(shared_state.GetCounter() == 2)
<: "Test2 PASS: alias increment visible from direct import\n"

# ============================================================
# Test 3: Direct list append, visible from alias
# ============================================================
shared_state.AddItem("direct-item")
assert(alias_caller.ReadItemsLen() == 1)
<: "Test3 PASS: direct list append visible from alias import\n"

# ============================================================
# Test 4: Alias list append, visible from direct
# ============================================================
alias_caller.AddItem("alias-item")
assert(shared_state.GetItemsLen() == 2)
<: "Test4 PASS: alias list append visible from direct import\n"

# ============================================================
# Test 5: Dict mutation via alias, visible from direct
# ============================================================
alias_caller.DoSetConfig("alias-key", "alias-val")
assert(shared_state.GetConfigLen() == 1)
<: "Test5 PASS: alias dict mutation visible from direct import\n"

# ============================================================
# Test 6: Mixed operations preserve state
# ============================================================
shared_state.SetConfig("direct-key", "direct-val")
shared_state.IncrementCounter()
alias_caller.IncrementCounter()

assert(shared_state.GetCounter() == 4)
assert(shared_state.GetConfigLen() == 2)
assert(alias_caller.ReadCounter() == 4)
assert(alias_caller.ReadConfigLen() == 2)
<: "Test6 PASS: mixed operations preserve shared state\n"

<: "=== Path alias dedup tests all PASS ===\n"
