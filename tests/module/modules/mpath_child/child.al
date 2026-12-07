#!al
# Child driver for the AL_MODULE_PATH multi-path test. The parent injects
# a two-entry AL_MODULE_PATH (with empty entries) and spawns this script:
# the import assertions here resolve through the environment variable only.
# argv: <this script> <dirA> <dirB>

import sys
import path

dirA = sys.argv[1]
dirB = sys.argv[2]

# SPEC combination order: the entry script directory first, then the
# AL_MODULE_PATH entries in order (empty entries skipped), then the
# interpreter-relative lib directory and the system module directory.
here = path.resolve(path.dirName(sys.argv[0]))
plist = sys.path
assert(plist.len >= 3, "sys.path must carry entry dir + injected entries, got " + str(plist.len))
assert(plist[0] == here, "sys.path[0] must be the entry script directory, got " + str(plist[0]))
assert(plist[1] == dirA, "sys.path[1] must be the first injected entry, got " + str(plist[1]))
assert(plist[2] == dirB, "sys.path[2] must be the second injected entry, got " + str(plist[2]))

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
