#!al
# Guard (macOS Seatbelt / Linux Landlock): the sandbox policy keeps
# terminal-device access working and the display grant is expressed,
# recorded and enforced. A terminal program the host runs inside a pty
# enters raw mode via tcsetattr on the inherited tty descriptor; the
# effective-policy event records the display grant; a malformed display
# value fails closed. On Linux the grant needs a display server in the
# environment: the guard starts Xvfb when the host has it, then checks that
# a sandboxed program completes the X11 handshake only with the grant. A
# kernel without the Landlock LSM skips the enforcement cases; Windows
# carries its own console path in the sandbox pty guard.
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

# Linux: the display grant has a target only when a display server is
# configured. Xvfb provides one on a host that has it; without it the
# display assertions cannot run there.
xvfb = void
if sys.platform == "linux" {
    hasXvfb = os.popen("command -v Xvfb 2>/dev/null").find("Xvfb") >= 0
    if hasXvfb {
        xvfb = os.spawn(["Xvfb", ":99", "-screen", "0", "640x480x24", "-nolisten", "tcp"])
        time.sleep(0.5)
        os.setEnv("DISPLAY", ":99")
    } else {
        fs.removeTree(scratch)
        print("SKIP safety sandbox display enforcement: no display server is available (Xvfb is not installed)")
        sys.exit(0)
    }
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

# 4) Linux: the display grant decides whether a sandboxed program reaches
#    the X11 display server. The handshake fixture runs under both policies.
if sys.platform == "linux" {
    x11Child = dir + "/sandbox_x11_child.al"
    granted = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("x11_granted.json", true) + "\" \"" + x11Child +
                       "\" 2>&1")
    assert(granted.find("X11-OK") >= 0, "the display grant must let a sandboxed program reach the X11 server: " + granted)
    withheld = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("x11_withheld.json", false) + "\" \"" + x11Child +
                        "\" 2>&1")
    assert(withheld.find("X11-DENIED") >= 0,
           "without the display grant a sandboxed program must not reach the X11 server: " + withheld)
}

if xvfb != void {
    os.kill(xvfb.pid(), 15)
    xvfb.wait()
}
fs.removeTree(scratch)
print("PASS safety sandbox display")
