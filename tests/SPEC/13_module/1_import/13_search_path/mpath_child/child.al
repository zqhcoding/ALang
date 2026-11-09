#!al
# Child driver for the SPEC 13.1.13 multi-path test: the parent injects a
# two-entry AL_MODULE_PATH and spawns this script; both fixture imports
# resolve through the variable only.

import envmod
import envother

assert(envmod.Mark == "A", "first AL_MODULE_PATH entry must win, got " + str(envmod.Mark))
assert(envother.Mark == "X", "second AL_MODULE_PATH entry must be searched, got " + str(envother.Mark))

<: "SPEC_MPATH_OK\n"
