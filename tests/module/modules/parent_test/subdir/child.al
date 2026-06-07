#!al
# Child module that imports parent directory module

# This module imports ../math from parent directory
import ../math

name = "child_module"

function GetParentPi() {
  return math.PI
}

function CallParentAdd(a, b) {
  return math.add(a, b)
}