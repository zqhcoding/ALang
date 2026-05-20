#!al
# Module B for circular import testing
# NOTE: Does not actually import circular_a to avoid infinite recursion
# Circular import support is not yet implemented

VALUE_B = 200

function get_b() {
  return VALUE_B
}