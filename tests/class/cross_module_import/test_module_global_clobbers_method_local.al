# Bug reproduction: module-global store inside a class method clobbers a
# method-local slot when the module symbol index collides with the local
# slot offset.
#
# This mirrors the lama crash in agent/tui/input.al: the Enter handler
# computes `textResult = lines.join("\n")` (a method-local at slot 48) and
# then writes module globals `_draftInput = ""` / `_historyDirty = true`
# (compiled to StoreGlobal with those offsets). InstStoreGlobal's
# moduleObject path writes the value into the *method's* LocalVars()
# array at the same offset, so textResult (slot 48) is silently replaced
# and the later `textResult.trim()` fails with:
#   expected object or string slot for CallMethod, got: bool
#
# Expected (correct) behavior: the method-local sentinel must be returned
# unchanged after the extern module-global write.
# Actual (buggy VM): the method local is overwritten by the module-global
# value (bool true).

import slotcollision_lib as sc

t = sc.Test()
r = t.corrupt()
<: "corrupt() returned type=" + type(r).name + " val=" + str(r) + "\n"
assert(r == "<OK l47>", "external module-global store must NOT overwrite a method-local slot")
<: "PASS: module-global store does not clobber method locals"
