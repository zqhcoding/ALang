#!al
# Fixture module for the AL_MODULE_PATH multi-path test. Lives in the
# first search directory (mpath_a); only reachable when the loader
# searches every entry of the variable.

Mark = "A"

function Double(n) {
  return n * 2
}
