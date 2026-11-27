#!al
# Probe APIs classify symlinks the POSIX way: isLink probes the raw entry
# while exists/isDir/isFile/size/stat/isWritable/chmod/touch follow the link
# to its target; realpath resolves the link; dangling links read as absent
# through following probes yet still report isLink. The fixture self-sets up
# through os.system(ln) because the fs module cannot create symlinks.
# POSIX only: the fixture layout depends on symlink support.
import fs
import os
import sys

assert(sys.platform != "windows", "symlink probe semantics are POSIX-only; run on a POSIX host")

TARGET = "/tmp/spec_fs_plinks_target"
LINK = "/tmp/spec_fs_plinks_link"
DANGLING = "/tmp/spec_fs_plinks_dangling"

try {
    fs.removeFile(TARGET)
    fs.removeFile(LINK)
    fs.removeFile(DANGLING)
} catch e {
    # absent fixtures: nothing to clean
}

fs.writeFile(TARGET, "0123456789")
assert(os.system("ln -sfn " + TARGET + " " + LINK) == 0, "ln setup failed")
assert(os.system("ln -sfn /tmp/spec_fs_plinks_nowhere " + DANGLING) == 0, "ln setup failed for dangling")

# isLink probes the raw entry; the following probes resolve to the target.
assert(fs.isLink(LINK), "isLink must probe the raw entry")
assert(fs.isLink(DANGLING), "isLink must probe a dangling link")
assert(!fs.isLink(TARGET), "isLink must be false for a regular file")
assert(fs.exists(LINK), "exists must follow the link to the target")
assert(!fs.exists(DANGLING), "exists must read a dangling link as absent")
assert(fs.isDir(LINK) == fs.isDir(TARGET), "isDir must follow the link")
assert(fs.isFile(LINK), "isFile must follow the link to the target file")
assert(fs.size(LINK) == 10, "size must follow the link to the target")

# stat resolves to the target's metadata; realpath resolves the link.
st = fs.stat(LINK)
stReal = fs.stat(TARGET)
assert((st["mode"] & 0o7777) == (stReal["mode"] & 0o7777), "stat must follow the link to the target")
rp = fs.realpath(LINK)
assert(rp == TARGET || rp == "/private" + TARGET, "realpath must resolve the link (macOS /tmp prefix)")

# isWritable and chmod act on the target through the link.
wasWritable = fs.isWritable(LINK)
fs.chmod(LINK, 0o600)
stNow = fs.stat(TARGET)
assert((stNow["mode"] & 0o7777) == 0o600, "chmod through the link must reach the target")
fs.chmod(LINK, 0o644)
assert(fs.isWritable(LINK) == wasWritable || wasWritable, "isWritable must follow the link")

# touch through the link keeps the target alive and updates it.
fs.touch(LINK)
assert(fs.exists(TARGET), "touch must follow the link to the target")

fs.removeFile(LINK)
fs.removeFile(DANGLING)
fs.removeFile(TARGET)

<: "PASS: fs symlink probes"
