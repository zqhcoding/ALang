#!al
# Test: Class inheritance across different import paths
#
# Scenario:
#   Main imports class_inheritance_base  → modules/class_inheritance_base.al
#   subdir/class_inheritance_consumer imports ../class_inheritance_base
#       → resolves to same file via "../" path
#
# Bug: different relative path strings created separate module instances,
#      causing Child (defined in consumer) to inherit from a Base that
#      lacks inherited methods.
#
# Expected: Child.foo() returns "base_foo", Child.bar() returns "base_bar"

import modules/class_inheritance_base
import modules/subdir/class_inheritance_consumer

# Test 1: Direct Base class usage
b = class_inheritance_base.Base()
assert(b.foo() == "base_foo")
assert(b.bar() == "base_bar")
<: "Test1 PASS: direct Base class works\n"

# Test 2: Child class created by consumer — inherits Base methods
c = class_inheritance_consumer.NewChild()
ret = c.foo()
assert(ret == "base_foo", %"expected 'base_foo' but got '{ret}'")
ret2 = c.bar()
assert(ret2 == "base_bar", %"expected 'base_bar' but got '{ret2}'")
<: "Test2 PASS: Child.foo() and Child.bar() inherited correctly\n"

# Test 3: Child-specific method
ret3 = c.childOnly()
assert(ret3 == "child")
<: "Test3 PASS: Child.childOnly() works\n"

# Test 4: Call via consumer function
ret4 = class_inheritance_consumer.CallFooFromChild()
assert(ret4 == "base_foo")
ret5 = class_inheritance_consumer.CallBarFromChild()
assert(ret5 == "base_bar")
ret6 = class_inheritance_consumer.CallChildOnly()
assert(ret6 == "child")
<: "Test4 PASS: all calls via consumer functions work\n"

<: "=== Class inheritance dedup tests all PASS ===\n"
