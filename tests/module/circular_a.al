#!al
# Module A for circular import testing - imports circular_b (creates circular dependency)

import circular_b

VALUE_A = 100

function GetA() {
  return VALUE_A
}

function GetCombined() {
  return VALUE_A + circular_b.VALUE_B
}