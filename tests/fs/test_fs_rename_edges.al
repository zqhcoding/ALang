#!al
# fs.rename edge scenarios beyond the basics: replace an existing file,
# file-onto-directory and directory-onto-file conflicts (typed OSErrors),
# same-path rename as a no-op, moving between directories, and a symlink
# moved as the link itself (POSIX symlink support required for that shape).
import fs
import os
import sys

BASE = "/tmp/alang_rename_edges"
if sys.platform == "windows" {
  BASE = os.getEnv("TEMP") + "/alang_rename_edges"
}
if fs.exists(BASE) {
  fs.removeTree(BASE)
}
fs.mkDir(BASE + "/d1", true, false)
fs.mkDir(BASE + "/d2", true, false)
fs.writeFile(BASE + "/d1/a.txt", "A")
fs.writeFile(BASE + "/d1/b.txt", "B")

# 1) Renaming onto an existing FILE replaces it atomically.
fs.rename(BASE + "/d1/a.txt", BASE + "/d1/b.txt")
assert(!fs.exists(BASE + "/d1/a.txt"), "the source entry is gone")
assert(fs.readFile(BASE + "/d1/b.txt") == "A", "the destination file was replaced by the source")

# 2) File onto an existing DIRECTORY fails; the directory survives.
threw = false
try {
  fs.rename(BASE + "/d1/b.txt", BASE + "/d1")
} catch e {
  # POSIX pins the class; Windows maps directory-target renames to a
  # different error family - the contract is failure itself.
  threw = sys.platform == "windows" || type(e).name == "OSError" || type(e).name == "IsADirectoryError"
}
assert(threw, "renaming a file onto a directory must fail")
assert(fs.isDir(BASE + "/d1") && fs.readFile(BASE + "/d1/b.txt") == "A", "both entries survive")

# 3) Directory onto an existing FILE fails; both survive.
threw = false
try {
  fs.rename(BASE + "/d1", BASE + "/d1/b.txt")
} catch e {
  threw = sys.platform == "windows" || type(e).name == "OSError" || type(e).name == "NotADirectoryError"
}
assert(threw, "renaming a directory onto a file must fail")
assert(fs.isDir(BASE + "/d1") && fs.readFile(BASE + "/d1/b.txt") == "A", "both entries survive")

# 4) Same-path rename is a no-op success.
fs.rename(BASE + "/d1/b.txt", BASE + "/d1/b.txt")
assert(fs.readFile(BASE + "/d1/b.txt") == "A", "same-path rename keeps the content")

# 5) Moving between directories re-parents the entry.
fs.rename(BASE + "/d1/b.txt", BASE + "/d2/moved.txt")
assert(!fs.exists(BASE + "/d1/b.txt") && fs.readFile(BASE + "/d2/moved.txt") == "A",
       "the entry moved across directories")

# 6) A symbolic link moves as the link itself.
if sys.platform != "windows" {
  fs.writeFile(BASE + "/target.txt", "T")
  assert(os.system("ln -sfn " + BASE + "/target.txt " + BASE + "/d1/lnk") == 0, "ln setup failed")
  fs.rename(BASE + "/d1/lnk", BASE + "/d2/lnk")
  assert(fs.isLink(BASE + "/d2/lnk"), "the link moves as the link")
  assert(fs.readFile(BASE + "/d2/lnk") == "T", "the moved link still resolves to its target")
}

fs.removeTree(BASE)

<: "PASS: rename edges"
