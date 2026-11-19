#!al

# SPEC 26.1: als --check prints a JSON array of diagnostics and exits 1 when
# errors exist, 0 for clean files. Statement-level recovery reports
# multiple errors from one file.

import fs
import json
import os
import time

# Locate als relative to the working directory (repo root, tests/, or a
# category dir); the exe suffix is part of the name on Windows.
isWin = os.uname().get("sysname", "").contains("Win")
binName = isWin ? "als.exe" : "als"
alsPath = ""
paths = ["output/bin/" + binName, "../output/bin/" + binName, "../../output/bin/" + binName,
    "../../../output/bin/" + binName]
for cand : paths {
    if fs.exists(cand) {
        alsPath = cand
        break
    }
}
assert(alsPath != "", "als binary not found")

badPath = "/tmp/spec_als_check_bad.al"
fs.writeFile(badPath, "a = 1\nx = )\nb = 2\ny = }\nc = 3\n")
p = os.spawn([alsPath, "--check", badPath])
out = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && out == "" {
    s = p.read()
    if s != "" {
        out += s
    }
    time.sleep(0.01)
}
code = p.wait()
assert(code == 1, "errors exit 1, got " + str(code))
diags = json.loads(out)
assert(diags.len == 2, "recovery reports both statement errors, got " + str(diags.len))
d = diags[0]
assert(d.get("severity") == "error", "severity field")
assert(d.get("line") >= 1, "1-based line field")
assert(d.get("col") >= 1, "1-based col field")
assert(d.get("len") >= 1, "byte length field")
assert(d.get("message").len > 0, "message field")
assert(d.get("file") == badPath, "file field")

okPath = "/tmp/spec_als_check_ok.al"
fs.writeFile(okPath, "x = 1\n<: x\n")
p2 = os.spawn([alsPath, "--check", okPath])
out2 = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && out2 == "" {
    s = p2.read()
    if s != "" {
        out2 += s
    }
    time.sleep(0.01)
}
assert(p2.wait() == 0, "clean file exits 0")
assert(json.loads(out2).len == 0, "clean file yields no diagnostics")

fs.removeFile(badPath)
fs.removeFile(okPath)
<: "PASS: als --check diagnostics contract\n"
