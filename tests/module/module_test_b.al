#!al
# Module B: exports E, and uses module_test_a

import module_test_a

E = 2.71828
VERSION = "1.0"

function Subtract(a, b) {
  return a - b
}

function AddViaA(x, y) {
  return module_test_a.Add(x, y)
}

function Combined() {
  return module_test_a.PI + E
}

function Description() {
  return "Module B with E and access to A"
}