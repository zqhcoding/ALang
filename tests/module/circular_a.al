#!al
# Module A for circular import testing - imports circular_b (creates circular dependency)

import circular_b

VALUE_A = 100

function get_a() {
  return VALUE_A
}

function get_combined() {
  return VALUE_A + circular_b.VALUE_B
}