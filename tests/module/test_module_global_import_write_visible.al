#!al
# Test: module globals written by the module's own top-level self-call at
# import time must be visible to a cross-module reader.
#
# Bug (VM frame-recycle re-homing of module globals): the scalar write
# lands in a stale slot and the cross-module function-frame read sees the
# initial value; the container write survives only because the re-homed
# slot aliases the same object.
#
# Observed: Label() == "" (initial value). Expected: "self-at-import".
# The container shape is pinned as a regression guard for the same path.

import mod_import_write

l = mod_import_write.Label()
<: %"label = {l}\n"
assert(l == "self-at-import", "import-time scalar write visible cross-module, got " + str(l))

h = mod_import_write.HasHit("boot")
<: %"hit = {h}\n"
assert(h == true, "import-time container write visible cross-module")

<: "module_global_import_write_visible: passed"
