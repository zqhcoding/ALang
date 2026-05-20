#!al
# Child module that imports parent directory module

# This module imports ../math from parent directory
import ../math

name = "child_module"

function get_parent_pi() {
  return math.PI
}

function call_parent_add(a, b) {
  return math.add(a, b)
}