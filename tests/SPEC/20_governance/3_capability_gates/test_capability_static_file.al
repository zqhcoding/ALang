#!al
# http.staticFile gates the RESOLVED served path as fs.read (the module
# computes it from the URL, so the call-boundary gate cannot judge it), and
# never serves outside rootDir: a symlink planted in the root, an encoded or
# plain traversal, and a NUL in the path all answer 404. Fixture tree lives
# under /tmp; the "outside" file must exist so a broken containment would
# actually serve it.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

child = dir + "/static_file_child.al"
ROOT = "/tmp/alang_static_root"
OUTSIDE = "/tmp/alang_static_outside.txt"

try {
  fs.removeTree(ROOT)
  fs.removeFile(OUTSIDE)
} catch e {
  # absent fixtures: nothing to clean
}
fs.mkDir(ROOT + "/sub", true, false)
fs.writeFile(ROOT + "/hello.txt", "hi")
fs.writeFile(ROOT + "/sub/index.html", "<p>idx</p>")
fs.writeFile(OUTSIDE, "outside-content")
assert(os.system("ln -sfn " + OUTSIDE + " " + ROOT + "/link.txt") == 0, "ln setup failed")

# 1) Ungated serve inside the root: 200 with the file body.
r = os.popen(%"{bin} {child} {ROOT} /hello.txt 2>&1")
assert(r.find("STATUS=200") >= 0, %"ungated in-root serve must be 200, got: {r}")

# 2) Directory request resolves to index.html.
r = os.popen(%"{bin} {child} {ROOT} /sub 2>&1")
assert(r.find("STATUS=200") >= 0 && r.find("idx") >= 0, %"dir request must serve index.html, got: {r}")

# 3) Plain and percent-encoded traversal stay 404.
r = os.popen(%"{bin} {child} {ROOT} /../alang_static_outside.txt 2>&1")
assert(r.find("STATUS=404") >= 0, %"plain traversal must 404, got: {r}")
r = os.popen(%"{bin} {child} {ROOT} /%2e%2e/alang_static_outside.txt 2>&1")
assert(r.find("STATUS=404") >= 0, %"encoded traversal must 404, got: {r}")

# 4) A symlink inside the root pointing outside stays 404 - containment is
#    unconditional, not a gate feature, and the outside file's content never
#    leaks through the response.
r = os.popen(%"{bin} {child} {ROOT} /link.txt 2>&1")
assert(r.find("STATUS=404") >= 0, %"root symlink escape must 404, got: {r}")
assert(r.find("outside-content") < 0, %"the symlink escape must not leak the outside content, got: {r}")
r = os.popen(%"{bin} {child} {ROOT} /%6cink.txt 2>&1")
assert(r.find("STATUS=404") >= 0, %"encoded symlink name must 404 too, got: {r}")
assert(r.find("outside-content") < 0, %"the encoded escape must not leak the outside content, got: {r}")

# 5) A NUL byte in the path answers 404 instead of serving a truncated name.
#    The truncation-lands-on-a-real-file shape matters most: /hello.txt%00x
#    would truncate onto the existing hello.txt, and a broken implementation
#    would serve it with its body.
r = os.popen(%"{bin} {child} {ROOT} /hello%00.txt 2>&1")
assert(r.find("STATUS=404") >= 0, %"NUL-bearing path must 404, got: {r}")
r = os.popen(%"{bin} {child} {ROOT} /hello.txt%00x 2>&1")
assert(r.find("STATUS=404") >= 0, %"a NUL truncating onto an existing file must 404, got: {r}")
assert(r.find("BODY=hi") < 0, %"the truncated name must not serve the real file body, got: {r}")

# 6) Gated with fs.read on the root: the serve proceeds.
r = os.popen(%"{bin} --permission --allow-fs-read={ROOT} {child} {ROOT} /hello.txt 2>&1")
assert(r.find("STATUS=200") >= 0, %"fs.read grant on the root must admit the serve, got: {r}")

# 7) Gated without any fs.read grant: denied naming fs.read on the resolved
#    path, and nothing leaks.
r = os.popen(%"{bin} --permission {child} {ROOT} /hello.txt 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"ungated fs must deny the serve, got: {r}")
assert(r.find("STATUS=200") < 0, %"the denied serve must not answer 200, got: {r}")

# 8) Audit mode: the serve proceeds and one structured line lands on stderr.
r = os.popen(%"{bin} --permission --permission-audit {child} {ROOT} /hello.txt 2>&1")
assert(r.find("STATUS=200") >= 0, %"audit mode must not deny, got: {r}")
assert(r.find("[CAPABILITY-AUDIT]") >= 0 && r.find("\"capability\":\"fs.read\"") >= 0,
       %"audit line must name fs.read, got: {r}")

fs.removeTree(ROOT)
fs.removeFile(OUTSIDE)

<: "PASS: capability staticFile serving"
