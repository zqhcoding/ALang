#!al
# Single-file write and read APIs follow POSIX leaf-symlink semantics: the
# operation lands on the link's target. writeFile/appendFile/writeBytes/
# copyFile/open("w"/"a") write the target through the link, readFile reads
# the target, and exclusive-create ("x") collides with the occupied name.
# Dangling links surface the standard ENOENT path. The fixture self-sets up
# through os.system(ln) because the fs module cannot create symlinks.
# POSIX only: the fixture layout depends on symlink support.
import fs
import os
import sys

assert(sys.platform != "windows", "leaf-symlink write semantics are POSIX-only; run on a POSIX host")

TARGET = "/tmp/spec_fs_wlinks_target"
LEAF = "/tmp/spec_fs_wlinks_leaf"

try {
    fs.removeFile(TARGET)
    fs.removeFile(LEAF)
} catch e {
    # absent fixtures: nothing to clean
}

fs.writeFile(TARGET, "v0")
assert(os.system("ln -sfn " + TARGET + " " + LEAF) == 0, "ln setup failed")
assert(fs.isLink(LEAF), "fixture: LEAF must be a link")

# writeFile through the leaf writes the target content.
fs.writeFile(LEAF, "v1")
assert(fs.readFile(TARGET) == "v1", "writeFile must follow the leaf link")
assert(fs.readFile(LEAF) == "v1", "readFile through the leaf must read the target")

# appendFile through the leaf appends to the target.
fs.appendFile(LEAF, "-v2")
assert(fs.readFile(TARGET) == "v1-v2", "appendFile must follow the leaf link")

# writeBytes through the leaf writes raw bytes into the target.
fs.writeBytes(LEAF, b"\x01\x02")
raw = fs.readBytes(TARGET)
assert(raw.len == 2 && raw[0] == 1, "writeBytes must follow the leaf link")

# copyFile with a leaf-linked dst writes the target through the link (a
# distinct src keeps the scenario off the same-resolved-path degenerate case).
fs.writeFile("/tmp/spec_fs_wlinks_src2", "copied")
fs.copyFile("/tmp/spec_fs_wlinks_src2", LEAF)
assert(fs.readFile(TARGET) == "copied", "copyFile onto a leaf link must write the target")
assert(fs.readFile(LEAF) == "copied", "readFile through the leaf must read the updated target")

# open("w") truncates the target through the leaf.
f = fs.open(LEAF, "w")
f.write("v3")
f.close()
assert(fs.readFile(TARGET) == "v3", "open(w) must follow the leaf link")

# open("a") appends to the target through the leaf.
f = fs.open(LEAF, "a")
f.write("-v4")
f.close()
assert(fs.readFile(TARGET) == "v3-v4", "open(a) must follow the leaf link")

# open("r") reads the target through the leaf.
f = fs.open(LEAF, "r")
assert(f.read() == "v3-v4", "open(r) must follow the leaf link")
f.close()

# exclusive create on an occupied name fails regardless of the link.
threw = false
try {
    fs.open(LEAF, "x")
} catch e : FileExistsError {
    threw = true
}
assert(threw, "open(x) on a link whose target exists must raise FileExistsError")

# dangling leaf: writes create the target file at the link's destination.
DANGLEAF = "/tmp/spec_fs_wlinks_dangleaf"
DTARGET = "/tmp/spec_fs_wlinks_dtarget"
try {
    fs.removeFile(DTARGET)
    fs.removeFile(DANGLEAF)
} catch e {
    # absent fixtures: nothing to clean
}
assert(os.system("ln -sfn " + DTARGET + " " + DANGLEAF) == 0, "ln setup failed for dangling")
fs.writeFile(DANGLEAF, "created")
assert(fs.readFile(DTARGET) == "created", "writeFile must create the target behind a dangling leaf")
fs.removeFile(DANGLEAF)
assert(fs.exists(DTARGET), "removing the dangling leaf must keep the created target")
threw = false
try {
    fs.readFile(DANGLEAF)
} catch e : FileNotFoundError {
    threw = true
}
assert(threw, "readFile on a dangling leaf must raise FileNotFoundError")

fs.removeFile(TARGET)
fs.removeFile(DTARGET)

<: "PASS: fs leaf-symlink write semantics"
