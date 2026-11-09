#!al
# Child driver for the AL_MODULE_PATH multi-path test. The parent injects
# a two-entry AL_MODULE_PATH (with empty entries) and spawns this script:
# every assertion here resolves through the environment variable only.
# argv: <this script> <dirA> <dirB>

import sys

dirA = sys.argv[1]
dirB = sys.argv[2]

# sys.path mirrors the variable's split: empty entries skipped, order kept.
plist = sys.path
assert(plist.len >= 2, "sys.path must list the AL_MODULE_PATH entries, got " + str(plist.len))
assert(plist[0] == dirA, "sys.path[0] must be the first entry, got " + str(plist[0]))
assert(plist[1] == dirB, "sys.path[1] must be the second entry, got " + str(plist[1]))

# Imports resolve through both entries: modA lives only in dirA, modB
# only in dirB; the same-name shadow exists in both and the first
# entry must win.
import modA
import modB
import shadow

assert(modA.Mark == "A", "modA must resolve from the first entry, got " + str(modA.Mark))
assert(modA.Double(4) == 8, "modA.Double broken")
assert(modB.Mark == "B", "modB must resolve from the second entry, got " + str(modB.Mark))
assert(modB.Triple(3) == 9, "modB.Triple broken")
assert(shadow.Mark == "first", "first AL_MODULE_PATH entry must win, got " + str(shadow.Mark))

<: "MPATH_CHILD_OK\n"
