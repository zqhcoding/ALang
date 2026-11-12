#!al
# SPEC 16.3 fs.copyFile preserveMeta: preserveMeta=true applies the source's
# permission bits and atime/mtime to the copy in both execution modes
# (synchronous main context and background-worker coroutine context).
# POSIX only: Windows preserves mtime only.
import fs
import sys
import time

assert(sys.platform != "windows", "mode assertions are POSIX-only; run on a POSIX host")

base = "/tmp/spec_copy_meta"
if fs.exists(base) {
  fs.removeTree(base)
}
fs.mkDir(base)
fs.writeFile(base + "/src.txt", "copy me")
fs.chmod(base + "/src.txt", 0o604)
srcSt = fs.stat(base + "/src.txt")

# 1) preserveMeta=true (sync path): mode and mtime match the source.
fs.copyFile(base + "/src.txt", base + "/dst_sync.txt", preserveMeta=true)
dstSt = fs.stat(base + "/dst_sync.txt")
assert((dstSt["mode"] & 0o7777) == 0o604, "sync preserved mode, got " + str(dstSt["mode"] & 0o7777))
assert(dstSt["mtime"] == srcSt["mtime"], "sync preserved mtime, got " + str(dstSt["mtime"]) + " want " + str(srcSt["mtime"]))

# 2) preserveMeta=true inside a coroutine (dual-mode worker path).
done = false
co {
  fs.copyFile(base + "/src.txt", base + "/dst_co.txt", preserveMeta=true)
}
deadline = time.monotonic() + 5.0
while !fs.exists(base + "/dst_co.txt") && time.monotonic() < deadline {
  time.sleep(0.05)
}
coSt = fs.stat(base + "/dst_co.txt")
assert((coSt["mode"] & 0o7777) == 0o604, "co preserved mode, got " + str(coSt["mode"] & 0o7777))
assert(coSt["mtime"] == srcSt["mtime"], "co preserved mtime, got " + str(coSt["mtime"]) + " want " + str(srcSt["mtime"]))

# 3) default false: content copies, metadata stays fresh (mode differs).
fs.copyFile(base + "/src.txt", base + "/dst_plain.txt")
plainSt = fs.stat(base + "/dst_plain.txt")
assert(fs.readFile(base + "/dst_plain.txt") == "copy me", "plain copy content")
assert((plainSt["mode"] & 0o7777) != 0o604, "plain copy must not preserve mode")

# 4) non-bool preserveMeta throws TypeError.
ok = false
try {
  fs.copyFile(base + "/src.txt", base + "/dst_bad.txt", preserveMeta="yes")
} catch e {
  ok = type(e).name == "TypeError"
}
assert(ok, "non-bool preserveMeta must throw TypeError")

fs.removeTree(base)
<: "PASS"
