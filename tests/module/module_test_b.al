#!al
# Module B: exports E, and uses module_test_a

import module_test_a

E = 2.71828
VERSION = "1.0"

function subtract(a, b) {
  return a - b
}

function add_via_a(x, y) {
  return module_test_a.add(x, y)
}

function combined() {
  return module_test_a.PI + E
}

function description() {
  return "Module B with E and access to A"
}