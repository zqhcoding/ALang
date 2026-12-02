#!al
# Guard: a dependency edit invalidates the importer's bytecode cache. The
# child module's cache bakes the cross-module base class's literal attribute
# defaults in, so a cache hit after an edit to the base module used to
# execute the OLD default value (cache-valid = stale-run).
import depfix_child

c = depfix_child.DepFixChild()
assert(c.lv() == 1, %"baked default starts at the fixture value, saw {c.lv()}")
<: "DEPFIX-STAGE1\n"
