#!al
# Module B for circular import testing - imports circular_a (creates circular dependency)

import circular_a

VALUE_B = 200

function get_b() {
  return VALUE_B
}

function get_combined() {
  return VALUE_B + circular_a.VALUE_A
}