# fa_ab171_probe.al -- TEMPORARY pty probe for the #171 A/B fixture app
# (agent/fa_refill_av/fa_ab171_app.al): spawns it under the pty, injects
# wheel-down events, dumps the raw decoded output stream to
# /tmp/fa_ab171_<tag>.txt for byte-level diffing. DELETE after the
# InstCallMethodImm fix lands.
import pty
import os
import time
import fs

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}


alBin = os.getEnv("AL_TEST_BIN")
if alBin == void || alBin == "" {
    fail("AL_TEST_BIN env not set")
}
tag = os.getEnv("AB_TAG", "on")
app = os.getCwd() + "/../alang/agent/fa_ab171_app.al"
if !fs.exists(app) {
    fail("fixture app missing: " + app)
}

os.setEnv("AL_MODULE_PATH", "../atui/native/lib")
p = pty.spawn([alBin, app], 40, 120)

acc = ""
deadline = time.monotonicMs() + 30000
while time.monotonicMs() < deadline {
    c = p.readBytes(4096)
    if c.len > 0 {
        acc = acc + c.decode()
        if acc.find("R0") >= 0 {
            break
        }
    }
    time.sleep(0.02)
}
if acc.find("R0") < 0 {
    <: "WARN: initial frame incomplete (R0)"
}
if !p.poll() {
    <: "WARN: child already dead at " + str(acc.len) + " chars"
    fs.writeFile("/tmp/fa_ab171_" + tag + "_dead.txt", acc)
    p.kill()
    exit(1)
}

i = 0
while i < 5 {
    p.write("\x1b[<65;10;10M")
    time.sleep(0.05)
    i += 1
}
deadline = time.monotonicMs() + 2000
while time.monotonicMs() < deadline {
    c = p.readBytes(4096)
    if c.len > 0 {
        acc = acc + c.decode()
    }
    time.sleep(0.02)
}

fs.writeFile("/tmp/fa_ab171_" + tag + ".txt", acc)
code = p.wait()
p.kill()
<: "child exit code: " + str(code) + " accLen=" + str(acc.len)
