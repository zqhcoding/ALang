#!al
# als --check CLI consistency: JSON diagnostics (multiple errors with
# recovery), exit codes, and clean files.

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

badPath = lsp_client.tmpBase + "/als_check_bad.al"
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
assert(code == 1, "--check exits 1 on errors, got " + str(code))
diags = json.loads(out)
assert(diags.len == 2, "--check reports both statement errors, got " + str(diags.len))
assert(diags[0].get("severity") == "error", "severity is error")
assert(diags[0].get("line") >= 1, "line is 1-based")
assert(diags[0].get("col") >= 1, "col is 1-based")
assert(diags[0].get("message").len > 0, "message text present")

okPath = lsp_client.tmpBase + "/als_check_ok.al"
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
code2 = p2.wait()
assert(code2 == 0, "--check exits 0 on clean files, got " + str(code2))
assert(json.loads(out2).len == 0, "clean file yields no diagnostics")

# The semantic pass surfaces compiler-level diagnostics on clean parses.
semPath = lsp_client.tmpBase + "/als_check_semantic.al"
fs.writeFile(semPath, "x : int = 5\nx = \"str\"\n")
p3 = os.spawn([alsPath, "--check", semPath, "--semantic"])
out3 = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && out3 == "" {
    s = p3.read()
    if s != "" {
        out3 += s
    }
    time.sleep(0.01)
}
code3 = p3.wait()
assert(code3 == 1, "semantic mismatch exits 1, got " + str(code3))
diags3 = json.loads(out3)
assert(diags3.len >= 1, "type mismatch reported")
assert(diags3[0].get("message").contains("type mismatch"), "message names the mismatch: " +
       diags3[0].get("message"))

fs.removeFile(badPath)
fs.removeFile(okPath)
fs.removeFile(semPath)

<: "PASS: als --check"
