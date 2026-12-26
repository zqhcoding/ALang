#!al
# Guard (macOS Seatbelt): the sandbox policy keeps terminal-device access
# working and the display grant is expressed and recorded. A terminal program
# the host runs inside a pty enters raw mode via tcsetattr on the inherited
# tty descriptor (file-ioctl); the effective-policy event records the display
# grant; a malformed display value fails closed. Linux runs the fail-closed
# case everywhere and skips the enforcement cases when its kernel does not
# enable the Landlock LSM; Windows carries its own console path verified in
# its platform round.
import fs
import os
import path
import pty
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
real = fs.realpath(scratch).replace("\\", "/")
rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

function PolicyPath(name, display) {
    policyPath = scratch + "/" + name
    if sys.platform == "darwin" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"none\",\"display\":" + str(display) + "}")
    } else if sys.platform == "windows" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + real + "\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"none\",\"display\":" + str(display) + "}")
    } else {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                                 "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"none\",\"display\":" + str(display) + "}")
    }
    return policyPath

}

if sys.platform == "windows" {
    print("SKIP safety sandbox display on Windows")
    sys.exit(0)
}

# 1) A malformed display value fails closed with the parse diagnostic
#    (rejected before any backend probe, so it holds on every host).
badPolicy = scratch + "/bad.json"
fs.writeFile(badPolicy, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                         "\"]},\"net\":\"none\",\"display\":\"yes\"}")
out = os.popen("\"" + bin + "\" --sandbox-os=\"" + badPolicy + "\" --code \"print(1)\" 2>&1")
assert(out.find("display must be true or false") >= 0, "a non-bool display value must fail closed: " + out)

landlockEnabled = true
if sys.platform == "linux" {
    probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("probe.json", true) +
                     "\" --code \"print(1)\" 2>&1")
    landlockEnabled = probe.find("Landlock is unavailable") < 0
}

if !landlockEnabled {
    fs.removeTree(scratch)
    print("SKIP safety sandbox display enforcement: this kernel does not enable the Landlock LSM")
    sys.exit(0)
}

# 2) The effective-policy event records the display grant.
evChild = scratch + "/ev.al"
fs.writeFile(evChild, "print(\"EV-OK\")\n")
evErr = scratch + "/events.log"
grantedPolicy = PolicyPath("granted.json", true)
rc = os.system("\"" + bin + "\" verify --sandbox-os=\"" + grantedPolicy + "\" --event-fd=2 \"" + evChild +
               "\" 2>" + evErr)
assert(rc == 0, "the granted display run must succeed: " + str(rc))
events = fs.readFile(evErr)
assert(events.find("\"display\":true") >= 0, "policy_effective must record the display grant: " + events)

# 3) A terminal program the host runs inside a pty enters raw mode inside
#    the sandbox and outputs a frame (the file-ioctl tty grant).
frameChild = scratch + "/frame.al"
frameScript = "setRawMode(true)\nprint(\"FRAME-OK\")\nsetRawMode(false)\n"
fs.writeFile(frameChild, frameScript)
p = pty.spawn([bin, "--sandbox-os=" + PolicyPath("frame.json", false), frameChild], 24, 80)
frame = ""
for i : range(80) {
    chunk = p.read(300)
    frame = frame + chunk
    if frame.find("FRAME-OK") >= 0 {
        break
    }
}
p.close()
assert(frame.find("FRAME-OK") >= 0, "a sandboxed terminal program must enter raw mode and draw a frame: " + frame)

fs.removeTree(scratch)
print("PASS safety sandbox display")
