#!al
# Module A for circular import testing
# NOTE: Does not actually import circular_b to avoid infinite recursion
# Circular import support is not yet implemented

VALUE_A = 100

function get_a() {
  return VALUE_A
}