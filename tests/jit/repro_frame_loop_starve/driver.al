# Driver for the livelock hand-over case (see README.md). Boots the
# FreeAccess app in a pty, drives a short interaction, and reports whether
# the app still produces output. frozen=true with ~95% main-thread CPU is
# the failing state; healthy runs keep growing the output stream.
import ../../../atui/tests/e2e/harness.Terminal as Terminal
import fs
import os
import time

SCRATCH = "/tmp/fa_e2e_smoke"
try {
    fs.removeTree(SCRATCH)
} catch e {
    # first run
}
fs.mkDir(SCRATCH + "/docs", true, false)
fs.writeFile(SCRATCH + "/readme.md", "# hello\n")
fs.copyFile("/Users/zqh/repo/freeaccess/tests/e2e/fixtures/pix.png",
    SCRATCH + "/pix.png")

os.setEnv("FA_START_DIR", SCRATCH)
os.setEnv("AL_LOG_MODULES", "vm:debug")
os.setEnv("AL_LOG_FILE", "/tmp/fa_vm.log")
os.setEnv("AL_LOG_OUTPUT", "none")

p = Terminal()
p.Init("/Users/zqh/repo/freeaccess/main.al", 30, 120)
p.WaitRow("fa_e2e_smoke", 8000)
p.Key("Down")
time.sleep(0.3)
p.Key("Enter")
time.sleep(0.8)
p.DrainFor(300)
pid = os.popen("pgrep -f 'freeaccess/main.al'").trim().split("\n")[0].trim()

p.Click(5, 17)
time.sleep(1.0)
p.DrainFor(200)
before = len(p.acc)
time.sleep(1.0)
p.DrainFor(200)
grown = len(p.acc) > before
<: %"[verdict] frozen=" + str(!grown) + " acc=" + str(len(p.acc))
if !grown {
    os.system("sample " + pid + " 3 -file /tmp/fa_freeze_all.txt > /dev/null 2>&1")
    <: %"[threads] " + os.popen("ps -M -p " + pid + " | head -12").trim().replace("\n", " || ")
}
