#!al
# SPEC 16.3 fs.mkDir mode parameter: every directory THIS call creates gets
# the requested permission bits (leaf and intermediate levels alike), filtered
# by the process umask. POSIX only: Windows ignores mode.
import fs
import sys

assert(sys.platform != "windows", "mode assertions are POSIX-only; run on a POSIX host")

base = "/tmp/spec_mkdir_mode"
if fs.exists(base) {
  fs.removeTree(base)
}

# 1) recursive=true: leaf AND every intermediate level get the mode.
#    Use 0o700: unaffected by any common umask (0o022 masks group/other write
#    bits only, owner bits stay).
fs.mkDir(base + "/p/q", recursive=true, mode=0o700)
stLeaf = fs.stat(base + "/p/q")
assert((stLeaf["mode"] & 0o7777) == 0o700, "leaf mode 0o700, got " + str(stLeaf["mode"] & 0o7777))
stMid = fs.stat(base + "/p")
assert((stMid["mode"] & 0o7777) == 0o700, "intermediate mode 0o700, got " + str(stMid["mode"] & 0o7777))

# 2) non-recursive creation with a custom mode.
fs.mkDir(base + "/single", mode=0o750)
stSingle = fs.stat(base + "/single")
assert((stSingle["mode"] & 0o7777) == 0o750, "single dir mode 0o750, got " + str(stSingle["mode"] & 0o7777))

# 3) default mode stays 0o755 filtered by umask: effective == 0o755 & ~umask.
#    Compute the umask the same way the call does: create a probe dir with the
#    maximally permissive 0o777 and read back what survived.
fs.mkDir(base + "/probe", mode=0o777)
umaskEffective = 0o777 & ~(fs.stat(base + "/probe")["mode"] & 0o777)
fs.mkDir(base + "/default")
stDefault = fs.stat(base + "/default")
assert((stDefault["mode"] & 0o7777) == (0o755 & ~umaskEffective),
  "default mode 0o755 & ~umask, got " + str(stDefault["mode"] & 0o7777))

# 4) errors: non-int mode -> TypeError; out-of-range -> ValueError.
ok = false
try {
  fs.mkDir(base + "/bad1", mode="x")
} catch e {
  ok = type(e).name == "TypeError"
}
assert(ok, "non-int mode must throw TypeError")
ok = false
try {
  fs.mkDir(base + "/bad2", mode=0o10000)
} catch e {
  ok = type(e).name == "ValueError"
}
assert(ok, "out-of-range mode must throw ValueError")
ok = false
try {
  fs.mkDir(base + "/bad3", mode=-1)
} catch e {
  ok = type(e).name == "ValueError"
}
assert(ok, "negative mode must throw ValueError")

# 5) existing directory with existOk=true ignores mode entirely.
fs.mkDir(base + "/single", existOk=true, mode=0o777)
stUnchanged = fs.stat(base + "/single")
assert((stUnchanged["mode"] & 0o7777) == 0o750, "existOk must not chmod, got " + str(stUnchanged["mode"] & 0o7777))

fs.removeTree(base)
<: "PASS"
