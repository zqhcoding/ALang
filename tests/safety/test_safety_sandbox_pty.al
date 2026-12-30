#!al
# Guard (macOS Seatbelt / Linux Landlock / Windows AppContainer): a terminal
# program runs inside the sandbox through a pty. In the first shape the
# sandboxed interpreter is the terminal program on a pty the host opened; in
# the second shape a sandboxed interpreter opens a pty of its own and runs a
# terminal program on it. Both programs switch their terminal to raw mode
# and draw one frame, which needs the terminal device access every sandbox
# backend keeps open.
import fs
import os
import path
import pty
import sys

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
real = fs.realpath(scratch).replace("\\", "/")
rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

function PolicyPath(name) {
    policyPath = scratch + "/" + name
    if sys.platform == "darwin" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real + "\"]},\"net\":\"none\"}")
    } else if sys.platform == "windows" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + real + "\",\"" + rootReal +
                                 "\"],\"write\":[\"" + real + "\"]},\"net\":\"none\"}")
    } else {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                                 "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"none\"}")
    }
    return policyPath
}

# A host whose kernel does not enable the Landlock LSM fail-closes every
# policy, so the runtime assertions cannot run there.
landlockEnabled = true
if sys.platform == "linux" {
    probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("probe.json") + "\" --code \"print(1)\" 2>&1")
    landlockEnabled = probe.find("Landlock is unavailable") < 0
}
if !landlockEnabled {
    fs.removeTree(scratch)
    print("SKIP safety sandbox pty: this kernel does not enable the Landlock LSM")
    sys.exit(0)
}

# 1) The sandboxed interpreter is the terminal program on a host-opened pty.
frameChild = dir + "/sandbox_frame_child.al"
p = pty.spawn([bin, "--sandbox-os=" + PolicyPath("frame.json"), frameChild], 24, 80)
frame = ""
for i : range(80) {
    frame = frame + p.read(300)
    if frame.find("FRAME-OK") >= 0 {
        break
    }
}
p.close()
assert(frame.find("FRAME-OK") >= 0, "a sandboxed terminal program must enter raw mode and draw a frame: " + frame)

# 2) A sandboxed interpreter opens its own pty and runs the terminal program
#    on it: the frame the inner program draws reaches the host.
innerParent = dir + "/sandbox_pty_parent.al"
inner = os.popen("\"" + bin + "\" --sandbox-os=" + PolicyPath("inner.json") + " \"" + innerParent + "\" 2>&1")
assert(inner.find("INNER-FRAME-OK") >= 0, "a pty opened inside the sandbox must carry a terminal frame: " + inner)

fs.removeTree(scratch)
print("PASS safety sandbox pty")
