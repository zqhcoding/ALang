#!al
# fs.removeDir refuses a symbolic link root with NotADirectoryError (rmdir(2)
# does not accept links) and never deletes the linked directory through the
# link - the link entry itself is removed with fs.removeFile. POSIX only:
# the fixture layout depends on symlink support.
import fs
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: removeDir symlink refusal is POSIX-only; run on a POSIX host\n"
    exit(0)
}

BASE = "/tmp/alang_rmdir_link"
EMPTY = BASE + "/empty"
NONEMPTY = BASE + "/nonempty"
DANGLE_TARGET = BASE + "/gone"

try {
  fs.removeTree(BASE)
} catch e {
  # absent fixture: nothing to clean
}
fs.mkDir(EMPTY, true, false)
fs.mkDir(NONEMPTY, true, false)
fs.writeFile(NONEMPTY + "/keep.txt", "keep")
assert(os.system("ln -sfn " + EMPTY + " " + BASE + "/link_empty") == 0, "ln setup failed")
assert(os.system("ln -sfn " + NONEMPTY + " " + BASE + "/link_nonempty") == 0, "ln setup failed")
assert(os.system("ln -sfn " + DANGLE_TARGET + " " + BASE + "/link_dangling") == 0, "ln setup failed")

# 1) Link to an EMPTY directory: refuse, keep both the link and the target.
threw = false
try {
  fs.removeDir(BASE + "/link_empty")
} catch e : NotADirectoryError {
  threw = true
}
assert(threw, "removeDir on a link to an empty dir must throw NotADirectoryError")
assert(fs.isDir(EMPTY), "the linked empty dir must survive the refused removeDir")
assert(fs.isLink(BASE + "/link_empty"), "the link itself must survive the refused removeDir")

# 2) Link to a NON-EMPTY directory: refuse, target content untouched.
threw = false
try {
  fs.removeDir(BASE + "/link_nonempty")
} catch e : NotADirectoryError {
  threw = true
}
assert(threw, "removeDir on a link to a non-empty dir must throw NotADirectoryError")
assert(fs.readFile(NONEMPTY + "/keep.txt") == "keep", "the linked non-empty dir must be untouched")

# 3) Dangling link: refuse the same way.
threw = false
try {
  fs.removeDir(BASE + "/link_dangling")
} catch e : NotADirectoryError {
  threw = true
}
assert(threw, "removeDir on a dangling link must throw NotADirectoryError")

# 3b) Spelled variants of a link must refuse the same way: a tilde-rooted
#     spelling and a trailing separator both name the link, never a
#     resolvable directory.
TILDE_LINK = os.getEnv("HOME") + "/alang_rmdir_link/link_nonempty"
threw = false
try {
  fs.removeDir(TILDE_LINK)
} catch e {
  threw = true
}
assert(threw, "removeDir must refuse the tilde-rooted link spelling")
assert(fs.readFile(NONEMPTY + "/keep.txt") == "keep", "the tilde spelling must not touch the target")
threw = false
try {
  fs.removeDir(BASE + "/link_nonempty/")
} catch e {
  threw = true
}
assert(threw, "removeDir must refuse the trailing-separator link spelling")
assert(fs.readFile(NONEMPTY + "/keep.txt") == "keep", "the trailing-separator spelling must not touch the target")

# 4) The documented escape hatch: removeFile takes the link itself, and the
#    target dir then removes normally.
fs.removeFile(BASE + "/link_empty")
assert(!fs.isLink(BASE + "/link_empty") && fs.isDir(EMPTY), "removeFile must take the link, not the target")
fs.removeDir(EMPTY)
assert(!fs.exists(EMPTY), "the empty dir removes normally once the link is gone")

fs.removeTree(BASE)

<: "PASS: removeDir refuses symlink roots"
