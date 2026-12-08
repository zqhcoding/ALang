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
# Separator-normalized compares: sys.path entries carry the native
# separator form, path.resolve may spell the same directory differently.
here = path.resolve(path.dirName(sys.argv[0])).replace("\\", "/")
plist = sys.path
norm = func(p) {
    return p.replace("\\", "/")
}
assert(plist.len >= 3, "sys.path must carry entry dir + injected entries, got " + str(plist.len))
assert(norm(plist[0]) == here, "sys.path[0] must be the entry script directory, got " + str(plist[0]))
assert(norm(plist[1]) == dirA.replace("\\", "/"), "sys.path[1] must be the first injected entry, got " + str(plist[1]))
assert(norm(plist[2]) == dirB.replace("\\", "/"), "sys.path[2] must be the second injected entry, got " + str(plist[2]))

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
