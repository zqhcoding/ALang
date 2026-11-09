#!al
# Fixture module for the AL_MODULE_PATH multi-path test. Lives in the
# second search directory (mpath_b); only reachable when the loader
# searches past the first entry.

Mark = "B"

function Triple(n) {
  return n * 3
}
