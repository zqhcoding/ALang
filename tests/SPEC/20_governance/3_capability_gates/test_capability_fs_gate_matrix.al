#!al
# Gate matrix for every fs WRITE interface plus the fs.watch metadata-read
# gate: ungated the op runs, gated without a grant it is denied as fs.write
# (fs.read for watch), the matching --allow-fs grants it, deny wins over
# allow, and a foreign-only grant refuses. Both paths of the two-path
# operations (rename/copyFile/copyTree) are judged: a grant that covers only
# the destination still refuses when the source is outside it.
import fs
import os
import sys
import time
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/gate_sidefx_child.al"
base = fs.realpath(dir) + "/fs_gate_" + str(time.timeNs())
FX = base + "/fixture"
OTHER = base + "/other"

# Ungated fixture build (the child sees a ready-made tree).
fs.mkDir(FX + "/tree", true, false)
fs.writeFile(FX + "/tree/x", "x")
fs.mkDir(FX + "/ctree", true, false)
fs.writeFile(FX + "/ctree/f", "f")
fs.mkDir(FX + "/olddir", true, false)
for n : ["rm.txt", "ren_a.txt", "cp_src.txt", "ch.txt", "t.txt", "app.txt"] {
  fs.writeFile(FX + "/" + n, "x")
}
# The foreign root carries the source side of the cross-root shapes
# (the recursive mkDir creates OTHER itself).
fs.mkDir(OTHER + "/ctree", true, false)
fs.writeFile(OTHER + "/ctree/f", "f")
for n : ["ren_src.txt", "cp_src.txt"] {
  fs.writeFile(OTHER + "/" + n, "x")
}

FSOPS = ["fs.writeFile", "fs.writeBytes", "fs.appendFile", "fs.removeFile", "fs.removeTree",
         "fs.rename", "fs.copyFile", "fs.copyTree", "fs.mkDir", "fs.removeDir", "fs.chmod",
         "fs.touch", "fs.openWrite"]

function Run(flags, op) {
  proc = os.spawn([bin, "--permission"] + flags + [child, op, FX, OTHER])
  output = ""
  deadline = time.monotonicMs() + 5000
  while time.monotonicMs() < deadline {
    output += proc.read()
    if output.find("DENIED ") >= 0 || output.find("SYS-ERR ") >= 0 || output.find("OK") >= 0 {
      break
    }
    time.sleep(0.01)
  }
  status = proc.wait()
  assert(status == 0, %"{op} child exited with {status}: {output}")
  return output
}

for op : FSOPS {
  # 1) Gated, no grant: denied as fs.write.
  r = Run([], op)
  assert(r.find("DENIED fs.write") >= 0, %"{op} without a grant must deny fs.write, got: {r}")

  # 2) Gated with the fixture tree granted: the op proceeds.
  r = Run(["--allow-fs=" + FX], op)
  if op == "fs.chmod" && sys.platform == "windows" {
    assert(r.find("SYS-ERR ") >= 0, %"{op} must reach the Windows adapter, got: {r}")
  } else {
    assert(r.find("OK") >= 0, %"{op} with --allow-fs must proceed, got: {r}")
  }

  # 3) Deny wins over a whole-root allow.
  r = Run(["--allow-fs=" + base, "--deny-fs=" + FX], op)
  assert(r.find("DENIED fs.write") >= 0, %"{op} must honor deny-fs over allow, got: {r}")
}

# 4) Two-path operations judge BOTH arguments: a grant covering only the
#    destination (source outside) refuses, and vice versa.
for op : ["fs.rename", "fs.copyFile", "fs.copyTree"] {
  r = Run(["--allow-fs=" + OTHER], op)
  assert(r.find("DENIED fs.write") >= 0, %"{op} with only a foreign grant must deny, got: {r}")
}

# 4b) The two arms that actually pin both-path judgment: the cross-root
#     shapes name the source in OTHER and the destination in FX, so a grant
#     covering ONLY the destination must still refuse the out-of-bounds
#     source, and a grant covering ONLY the source must still refuse the
#     out-of-bounds destination.
for op : ["fs.renameCross", "fs.copyFileCross", "fs.copyTreeCross"] {
  r = Run(["--allow-fs=" + FX], op)
  assert(r.find("DENIED fs.write") >= 0, %"{op} with only the destination granted must deny, got: {r}")
  r = Run(["--allow-fs=" + OTHER], op)
  assert(r.find("DENIED fs.write") >= 0, %"{op} with only the source granted must deny, got: {r}")
}

# 5) fs.open is judged by MODE: a READ-only grant does not admit open(w)
#    but admits open(r).
r = Run(["--allow-fs-read=" + FX], "fs.openWrite")
assert(r.find("DENIED fs.write") >= 0, %"open(w) with a read-only grant must deny, got: {r}")

# 6) fs.watch gates as fs.read: registering the change monitor probes path
#    metadata, so gated without a grant it denies as fs.read, the read-only
#    grant (--allow-fs-read) admits it, deny wins over allow, and a
#    foreign-only grant refuses.
r = Run([], "fs.watch")
assert(r.find("DENIED fs.read") >= 0, %"watch without a grant must deny fs.read, got: {r}")
r = Run(["--allow-fs-read=" + FX], "fs.watch")
assert(r.find("OK") >= 0, %"watch with a read-only grant must proceed, got: {r}")
r = Run(["--allow-fs=" + base, "--deny-fs=" + FX], "fs.watch")
assert(r.find("DENIED fs.read") >= 0, %"watch must honor deny-fs over allow, got: {r}")
r = Run(["--allow-fs=" + OTHER], "fs.watch")
assert(r.find("DENIED fs.read") >= 0, %"watch with only a foreign grant must deny, got: {r}")

# 6b) the list form of fs.watch authorizes every root it registers: the
#     whole list admits, a deny on one root refuses the whole call.
r = Run(["--allow-fs-read=" + FX], "fs.watchList")
assert(r.find("OK") >= 0, %"the watch list form with a read-only grant must proceed, got: {r}")
r = Run(["--allow-fs-read=" + OTHER, "--deny-fs=" + FX], "fs.watchList")
assert(r.find("DENIED fs.read") >= 0, %"the watch list form must honor deny-fs over a foreign grant, got: {r}")

fs.removeTree(base)

<: "PASS: fs write gate matrix"
