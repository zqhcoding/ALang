#!al
# Test cross-module variable assignment (writing to module-level vars from another module)

import module_test_a

# Read module variable (already works)
<: %"module_test_a.PI = {module_test_a.PI}\n"
<: %"module_test_a.VERSION = {module_test_a.VERSION}\n"

# Assign to module variable (new feature)
module_test_a.PI = 2.718
<: %"module_test_a.PI after assignment = {module_test_a.PI}\n"

assert(module_test_a.PI == 2.718)

module_test_a.VERSION = "2.0"
<: %"module_test_a.VERSION after assignment = {module_test_a.VERSION}\n"

assert(module_test_a.VERSION == "2.0")

<: "PASS: cross-module assignment\n"