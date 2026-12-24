#!al
# Child of the OnShutdown guard: registers three shutdown callbacks, cancels
# the second one, and exits. The callbacks that remain append their lines to
# the file named by the first script argument, last registered first.

import api_probe_mod
import sys

target = sys.argv[1]

api_probe_mod.onShutdownAppend(target, "first")
cancelled = api_probe_mod.onShutdownAppend(target, "cancelled")
api_probe_mod.onShutdownAppend(target, "second")

wasRegistered = api_probe_mod.onShutdownCancel(cancelled)
assert(wasRegistered == 1, "the registration to cancel exists")
assert(api_probe_mod.onShutdownCancel(cancelled) == 0, "a cancelled registration is gone")
