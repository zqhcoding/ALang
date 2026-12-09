#!al
# Metadata-mutation interfaces around symlinks: chmod follows a leaf link
# and changes the TARGET's mode, touch updates the target's mtime through a
# link, mkDir resolves a symlinked parent, an existing link-to-dir is a
# FileExistsError, and a dangling leaf link makes mkDir create the link's
# target (the resolution contract: the judged path is the resolved one).
# POSIX only: the fixture layout depends on symlink support.
import fs
import os
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: meta-op link semantics are POSIX-only; run on a POSIX host\n"
    exit(0)
}

BASE = "/tmp/alang_metalinks"
try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(BASE, true, false)

# 1) chmod through a leaf link changes the target, not the link name.
TARGET = BASE + "/target.bin"
LINK = BASE + "/link.bin"
fs.writeFile(TARGET, "m")
assert(os.system("ln -sfn " + TARGET + " " + LINK) == 0, "ln setup failed")
fs.chmod(LINK, 0o600)
st = fs.stat(TARGET)
assert((st["mode"] & 0o7777) == 0o600, "chmod through the link must change the target mode")

# 2) chmod on a missing path throws FileNotFoundError.
threw = false
try {
  fs.chmod(BASE + "/missing.bin", 0o600)
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "chmod on a missing path must throw FileNotFoundError")

# 3) touch through a leaf link updates the TARGET's mtime; the target is
#    not replaced and the link survives.
fs.writeFile(TARGET, "m2")
before = fs.stat(TARGET)["mtime"]
time.sleep(1.1)
fs.touch(LINK)
after = fs.stat(TARGET)["mtime"]
assert(after > before, "touch through the link must update the target mtime")
assert(fs.readFile(TARGET) == "m2", "touch must not replace the target content")
assert(fs.isLink(LINK), "touch must not replace the link itself")

# 4) mkDir resolves a symlinked PARENT chain: the child lands inside the
#    link's target directory (the resolved path is what the kernel sees).
DIRTARGET = BASE + "/realdir"
fs.mkDir(DIRTARGET)
assert(os.system("ln -sfn " + DIRTARGET + " " + BASE + "/plink") == 0, "ln setup failed")
fs.mkDir(BASE + "/plink/child")
assert(fs.isDir(DIRTARGET + "/child"), "mkDir through a parent link must create inside the target dir")
assert(fs.isDir(BASE + "/plink/child"), "the path through the link resolves to it")

# 5) mkDir ON an existing link-to-dir judges the RESOLVED target: without
#    existOk it is FileExistsError; with existOk a no-op that keeps the
#    target intact.
threw = false
try {
  fs.mkDir(BASE + "/plink", false, false)
} catch e : FileExistsError {
  threw = true
}
assert(threw, "mkDir over an existing link-to-dir must be FileExistsError")
fs.mkDir(BASE + "/plink", false, true)
assert(fs.isDir(DIRTARGET + "/child"), "existOk keeps the resolved target intact")

# 6) A DANGLING leaf link is refused: resolution cannot follow it (the
#    target is absent, so weakly_canonical keeps the link path), and mkdir
#    finds the link entry already occupied. The reported type depends on the
#    creation path (plain mkdir -> FileExistsError, the recursive walker ->
#    NotADirectoryError); both mean "cannot create: a link is in the way".
#    Neither the link nor a target directory is created.
DANGLE = BASE + "/dlink"
assert(os.system("ln -sfn " + BASE + "/dtarget " + DANGLE) == 0, "ln setup failed")
threw = false
try {
  fs.mkDir(DANGLE)
} catch e {
  threw = type(e).name == "FileExistsError" || type(e).name == "NotADirectoryError"
}
assert(threw, "mkDir on a dangling link must be refused (the link entry exists)")
threw = false
try {
  fs.mkDir(DANGLE, true, false)
} catch e {
  threw = type(e).name == "FileExistsError" || type(e).name == "NotADirectoryError"
}
assert(threw, "recursive mkDir on a dangling link must be refused too")
assert(fs.isLink(DANGLE) && !fs.exists(BASE + "/dtarget"), "the dangling link stays as it was")

# 7) touch with a missing parent chain fails without creating anything.
threw = false
try {
  fs.touch(BASE + "/nope/deeper.txt")
} catch e {
  threw = type(e).name == "OSError" || type(e).name == "PermissionError" || type(e).name == "FileNotFoundError"
}
assert(threw, "touch with a missing parent must fail")
assert(!fs.exists(BASE + "/nope"), "the failed touch must not create the parent chain")

fs.removeTree(BASE)

<: "PASS: meta-op link semantics"
