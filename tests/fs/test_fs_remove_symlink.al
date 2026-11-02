#!al
# Guard: fs.removeFile on a symbolic link removes the link itself, never
# the target (POSIX unlink semantics, SPEC 12.3.6).
#
# removeFile used to ResolvePath (weakly_canonical) the argument before
# deleting, so removing a link deleted the link's target file; a link to a
# directory even failed with IsADirectoryError while deleting nothing.
# Windows reparse points take the same raw-path branch; link creation is
# POSIX-only here, so the Windows arm is a SKIP (the adapter change is
# shared and verified by inspection).
import fs
import os
import sys
import time

if sys.platform == "windows" {
    print("SKIP: symlink fixture is POSIX-only (win reparse arm verified by inspection)")
    os.exit(0)
}

root = os.getEnv("TMPDIR")
if root == void || root == "" {
    root = os.getEnv("TEMP")
    if root == void || root == "" {
        root = "/tmp"
    }
}
dir = root + "/al_sym_remove_" + str(time.timeMs())
fs.mkDir(dir, true)

targetPath = dir + "/target.txt"
dirTarget = dir + "/target_dir"
linkPath = dir + "/link.txt"
dirLinkPath = dir + "/link_dir.txt"

fs.writeFile(targetPath, "payload")
fs.mkDir(dirTarget, true)

mk = os.system("ln -s target.txt " + linkPath)
assert(mk == 0, "fixture: ln -s file link failed, rc=" + str(mk))
mk = os.system("ln -s target_dir " + dirLinkPath)
assert(mk == 0, "fixture: ln -s dir link failed, rc=" + str(mk))

assert(fs.isDir(dirTarget) == true, "fixture: dir target exists")

fs.removeFile(linkPath)
assert(fs.exists(linkPath) == false, "link removed")
assert(fs.exists(targetPath) == true, "link target file survives removeFile(link)")
assert(fs.readFile(targetPath) == "payload", "target file content intact")

fs.removeFile(dirLinkPath)
assert(fs.exists(dirLinkPath) == false, "dir link removed")
assert(fs.isDir(dirTarget) == true, "link target directory survives removeFile(dir-link)")

# A plain file still removes normally; a real directory keeps the
# IsADirectoryError contract.
fs.removeFile(targetPath)
assert(fs.exists(targetPath) == false, "plain file removal unchanged")
dirErr = false
try {
    fs.removeFile(dirTarget)
} catch e {
    dirErr = e.message.contains("directory")
}
assert(dirErr, "removeFile(real dir) still raises IsADirectoryError")

fs.removeTree(dir)
<: "test_fs_remove_symlink: PASS"
