#!al
# Module B for circular import testing - imports circular_a (creates circular dependency)

import circular_a

VALUE_B = 200

function GetB() {
  return VALUE_B
}

function GetCombined() {
  return VALUE_B + circular_a.VALUE_A
}