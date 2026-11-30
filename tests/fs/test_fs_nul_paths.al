#!al
# Guard: fs path arguments carrying an embedded NUL byte refuse with
# ValueError - fs consumes paths as C strings, so a NUL would silently
# truncate onto the prefix path and land the delete/write on a target the
# caller never named. Each arm asserts the refusal AND that the prefix
# target is byte-for-byte untouched.
import fs

BASE = "/tmp/alang_fs_nul"
try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(BASE + "/build", true, false)
fs.writeFile(BASE + "/keep.txt", "keepme")

NUL = "\x00"

# 1) writeFile with a NUL suffix: refuse, keep.txt keeps its content.
threw = false
try {
  fs.writeFile(BASE + "/keep.txt" + NUL + ".bak", "overwritten")
} catch e : ValueError {
  threw = true
}
assert(threw, "writeFile with a NUL-bearing path must throw ValueError")
assert(fs.readFile(BASE + "/keep.txt") == "keepme", "the NUL writeFile must not touch the prefix target")

# 2) removeTree with a NUL in the name: refuse, the named tree survives.
threw = false
try {
  fs.removeTree(BASE + "/build" + NUL + "-old")
} catch e : ValueError {
  threw = true
}
assert(threw, "removeTree with a NUL-bearing path must throw ValueError")
assert(fs.isDir(BASE + "/build"), "the NUL removeTree must not delete the prefix tree")

# 3) rename with a NUL destination: refuse, the source stays in place.
threw = false
try {
  fs.rename(BASE + "/keep.txt", BASE + "/moved" + NUL + ".txt")
} catch e : ValueError {
  threw = true
}
assert(threw, "rename with a NUL-bearing destination must throw ValueError")
assert(fs.exists(BASE + "/keep.txt") && !fs.exists(BASE + "/moved.txt"),
       "the NUL rename must not move the source")

# 4) copyFile with a NUL source: refuse, no destination appears.
threw = false
try {
  fs.copyFile(BASE + "/keep.txt" + NUL + "x", BASE + "/out.txt")
} catch e : ValueError {
  threw = true
}
assert(threw, "copyFile with a NUL-bearing source must throw ValueError")
assert(!fs.exists(BASE + "/out.txt"), "the NUL copyFile must not create the destination")

# 5) The read family refuses the same way.
threw = false
try {
  fs.readFile(BASE + "/keep.txt" + NUL + "x")
} catch e : ValueError {
  threw = true
}
assert(threw, "readFile with a NUL-bearing path must throw ValueError")
threw = false
try {
  fs.open(BASE + "/open" + NUL + ".txt", "w")
} catch e : ValueError {
  threw = true
}
assert(threw, "open with a NUL-bearing path must throw ValueError")

fs.removeTree(BASE)

<: "PASS: fs NUL path rejection"
