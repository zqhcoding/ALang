#!al
# Destructive tree operations refuse a symbolic link at the path root, and
# rename acts on the link itself (rename(2) operates on the directory entry):
# the link's target tree survives every one of these calls. removeFile keeps
# its documented link-unlinking behavior, mkDir reports the dangling-link
# conflict instead of creating through it, and walk does not descend into
# directory symlinks. The fixture self-sets up through os.system(ln) because
# the fs module cannot create symlinks.
# POSIX only: the fixture layout depends on symlink support.
import fs
import os
import sys

assert(sys.platform != "windows", "symlink-root semantics are POSIX-only; run on a POSIX host")

REAL = "/tmp/spec_fs_links_real"
LINK = "/tmp/spec_fs_links_link"
DANGLING = "/tmp/spec_fs_links_dangling"

# Per-item cleanup: one missing fixture must not abort the sweep and leak
# the rest into the next run.
function dropTree(p) {
    try {
        fs.removeTree(p)
    } catch e {
        # absent fixture: nothing to clean
    }
}
function dropFile(p) {
    try {
        fs.removeFile(p)
    } catch e {
        # absent fixture: nothing to clean
    }
}

dropTree(REAL)
dropFile(LINK)
dropTree(DANGLING)
dropFile(DANGLING)
dropFile("/tmp/spec_fs_links_moved")
dropFile("/tmp/spec_fs_links_other")
dropFile("/tmp/spec_fs_links_flink")
dropFile("/tmp/spec_fs_links_freal")
dropTree("/tmp/spec_fs_links_src")
dropTree("/tmp/spec_fs_links_out")

fs.mkDir(REAL + "/deep", true, false)
fs.writeFile(REAL + "/deep/data.txt", "precious")
assert(os.system("ln -sfn " + REAL + " " + LINK) == 0, "ln setup failed for LINK")
assert(os.system("ln -sfn /tmp/spec_fs_links_nowhere " + DANGLING) == 0, "ln setup failed for DANGLING")
assert(fs.isLink(LINK) && fs.isDir(LINK), "fixture: LINK must be a link to a directory")

# removeTree on a link root refuses and keeps the target tree intact.
refused = false
try {
    fs.removeTree(LINK)
} catch e : OSError {
    refused = true
}
assert(refused, "removeTree must refuse a symlink root, not delete the target")
assert(fs.isLink(LINK), "removeTree removed the link itself")
assert(fs.readFile(REAL + "/deep/data.txt") == "precious", "removeTree deleted the target tree")

# copyTree refuses a link root on both sides.
srcCopy = "/tmp/spec_fs_links_src"
fs.mkDir(srcCopy, true, false)
fs.writeFile(srcCopy + "/f.txt", "x")
refused = false
try {
    fs.copyTree(LINK, "/tmp/spec_fs_links_out")
} catch e : OSError {
    refused = true
}
assert(refused, "copyTree must refuse a symlinked src root")
assert(!fs.exists("/tmp/spec_fs_links_out"), "copyTree created output despite refusing the src")
refused = false
try {
    fs.copyTree(srcCopy, LINK)
} catch e : OSError {
    refused = true
}
assert(refused, "copyTree must refuse a symlinked dst root")
assert(fs.readFile(REAL + "/deep/data.txt") == "precious", "copyTree wrote into the link target")

# rename acts on the link itself: the entry moves, the target tree stays.
fs.rename(LINK, "/tmp/spec_fs_links_moved")
assert(!fs.exists(LINK), "rename left the source link behind")
assert(fs.isLink("/tmp/spec_fs_links_moved"), "rename dereferenced the link instead of moving it")
assert(fs.readFile(REAL + "/deep/data.txt") == "precious", "rename moved the target tree")
fs.rename("/tmp/spec_fs_links_moved", LINK)
assert(fs.isLink(LINK) && fs.isDir(LINK), "rename back to LINK must restore the link entry")

# rename onto a link-to-directory entry replaces the LINK entry itself
# (rename(2) does not dereference the new side): the entry becomes the
# renamed file and the link's target tree is untouched.
fs.writeFile("/tmp/spec_fs_links_other", "B")
fs.rename("/tmp/spec_fs_links_other", LINK)
assert(!fs.isLink(LINK), "rename must replace the link entry itself")
assert(fs.readFile(LINK) == "B", "renamed file content must land at the entry")
assert(fs.readFile(REAL + "/deep/data.txt") == "precious", "rename through the dst link disturbed the target tree")

# rename onto a link-to-file replaces the LINK entry, not the target file.
FREAL = "/tmp/spec_fs_links_freal"
FLINK = "/tmp/spec_fs_links_flink"
fs.writeFile(FREAL, "A")
fs.writeFile("/tmp/spec_fs_links_other", "B")
assert(os.system("ln -sfn " + FREAL + " " + FLINK) == 0, "ln setup failed for FLINK")
fs.rename("/tmp/spec_fs_links_other", FLINK)
assert(!fs.isLink(FLINK), "rename must replace the link entry itself")
assert(fs.readFile(FLINK) == "B", "renamed file content must land at the entry")
assert(fs.readFile(FREAL) == "A", "rename through the dst link overwrote the target file")

# removeFile unlinks the link and keeps the target tree.
fs.removeFile(LINK)
assert(!fs.exists(LINK) && fs.isDir(REAL), "removeFile must unlink the link, not the target")
assert(os.system("ln -sfn " + REAL + " " + LINK) == 0, "ln restore failed")
fs.removeFile(DANGLING)
assert(!fs.exists(DANGLING), "removeFile must unlink a dangling link")

# mkDir through a dangling link conflicts with the occupied name and reports
# NotADirectoryError instead of creating anything. Re-assert the fixture is a
# genuinely dangling link first: a prior partial run can leave a real
# directory at that name, which changes the behavior under test.
dropTree(DANGLING)
dropFile(DANGLING)
assert(os.system("ln -sfn /tmp/spec_fs_links_nowhere " + DANGLING) == 0, "ln setup failed for DANGLING")
assert(fs.isLink(DANGLING) && !fs.exists(DANGLING), "fixture: DANGLING must be a dangling link")
threw = false
try {
    fs.mkDir(DANGLING + "/x", true, false)
} catch e : NotADirectoryError {
    threw = true
}
assert(threw, "mkDir through a dangling link must throw NotADirectoryError")
assert(!fs.exists("/tmp/spec_fs_links_nowhere"), "mkDir must not create through a dangling link")

# mkDir under a live link follows it (non-destructive standard semantics):
# the new directory appears inside the target tree.
fs.mkDir(LINK + "/newdir", true, false)
assert(fs.isDir(REAL + "/newdir"), "mkDir under a live link must resolve into the target tree")

# listDir on a link root lists the target entries (standard follow).
entries = fs.listDir(LINK)
found = false
for name : entries {
    if name == "deep" {
        found = true
    }
}
assert(found, "listDir on a link root must list the target entries")

# walk does not descend into directory symlinks: a self-referential loop
# inside the tree must terminate the traversal instead of hanging it.
assert(os.system("ln -sfn " + REAL + " " + REAL + "/loop") == 0, "ln setup failed for loop")
count = 0
for entry : fs.walk(REAL) {
    count += 1
    assert(count < 100, "walk descended into a directory symlink loop")
}
assert(count >= 2, "walk must still cover the real tree")

fs.removeTree(REAL)
dropFile(LINK)
dropFile(DANGLING)
dropFile(FLINK)
dropFile(FREAL)
dropFile("/tmp/spec_fs_links_other")
dropTree(srcCopy)

<: "PASS: fs symlink roots"
