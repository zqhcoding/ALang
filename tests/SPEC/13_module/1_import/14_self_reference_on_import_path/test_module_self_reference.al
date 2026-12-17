#!al
# A module-level function referencing itself by name must resolve on the
# imported-module call path: import -> module initializer -> _InitSeed ->
# _Entropy -> id(_Entropy). The same shape inside the entry script
# resolves fine, so the defect is specific to the imported-module call
# path.
#
# Observed (regression): RuntimeError "self reference in a frame without
# a running closure (closure identity missing on the call path)" raised
# from the module initializer; the import fails.
#
# Expected: the import completes and value == "module-ok".

import modself
assert(modself.value == "module-ok")
