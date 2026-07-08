#!al
# Test: Diamond import pattern with class inheritance
#
# Structure:
#   diamond_base.al  (defines Base with methods)
#   diamond_consumer_a.al  → imports Base by simple name, defines DerivedA(Base)
#   subdir/diamond_consumer_b.al → imports ../diamond_base.Base (different path),
#                                   defines DerivedB(Base)
#
# Main imports A and B, verifies both derived classes inherit Base methods.

import modules/diamond_consumer_a
import modules/subdir/diamond_consumer_b

# Test 1: Consumer A's DerivedA inherits from Base
a_inst = diamond_consumer_a.NewDerivedA()
assert(a_inst.greet() == "hello from A")
<: "Test1 PASS: DerivedA.greet() works\n"

# Test 2: Consumer B's DerivedB inherits from Base
b_inst = diamond_consumer_b.NewDerivedB()
assert(b_inst.greet() == "hello from B")
<: "Test2 PASS: DerivedB.greet() works\n"

# Test 3: Direct Base import and instantiation
import modules/diamond_base
b = diamond_base.Base()
assert(b.greet() == "hello")
<: "Test3 PASS: direct Base instantiation works\n"

<: "=== Diamond class inheritance dedup tests all PASS ===\n"
