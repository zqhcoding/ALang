#!al
# os.chDir around symlinks: a directory link is entered like a directory
# (getCwd reflects the resolved target), a dangling link refuses with
# FileNotFoundError, and a link-to-file still refuses with
# NotADirectoryError. POSIX only: the fixture layout depends on symlinks.
import fs
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: chDir link shapes are POSIX-only; run on a POSIX host\n"
    exit(0)
}

BASE = "/tmp/alang_cwdlink"
try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
origCwd = os.getCwd()
fs.mkDir(BASE + "/real", true, false)
fs.writeFile(BASE + "/plain.txt", "x")
assert(os.system("ln -sfn " + BASE + "/real " + BASE + "/lnk") == 0, "ln setup failed")
assert(os.system("ln -sfn " + BASE + "/absent_target " + BASE + "/dlink") == 0, "ln setup failed")

# 1) chDir through a directory link lands in the resolved target.
os.chDir(BASE + "/lnk")
cwd = os.getCwd()
rp1 = fs.realpath(cwd)
rp2 = fs.realpath(BASE + "/real")
assert(rp1 == rp2, %"chDir through a link must land in the target dir, got: {cwd}")

# 2) Relative paths compose against the link-entered cwd.
fs.writeFile("rel_marker.txt", "m")
assert(fs.readFile(BASE + "/real/rel_marker.txt") == "m", "relative writes land in the resolved cwd")
fs.removeFile(BASE + "/real/rel_marker.txt")

# 3) A dangling link refuses without changing the cwd.
threw = false
try {
  os.chDir(BASE + "/dlink")
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "chDir to a dangling link must throw FileNotFoundError")
assert(fs.realpath(os.getCwd()) == rp2, "the failed chDir must not change the cwd")

# 4) A link to a FILE is still not a directory.
threw = false
try {
  os.chDir(BASE + "/plain.txt")
} catch e : NotADirectoryError {
  threw = true
}
assert(threw, "chDir to a link-to-file must throw NotADirectoryError")

os.chDir(origCwd)
fs.removeTree(BASE)

<: "PASS: os chDir link shapes"
