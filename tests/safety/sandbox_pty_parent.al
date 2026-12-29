#!al
# Child fixture: runs a terminal program on a pty of its own and forwards the
# frame it drew. The host runs this script inside the sandbox, so the pty is
# opened and the program is started under the platform's sandbox.
import path
import pty
import sys

bin = sys.executable
frameChild = path.dirName(sys.argv[0]) + "/sandbox_frame_child.al"
p = pty.spawn([bin, frameChild], 24, 80)
frame = ""
for i : range(80) {
    frame = frame + p.read(300)
    if frame.find("FRAME-OK") >= 0 {
        break
    }
}
p.close()
if frame.find("FRAME-OK") >= 0 {
    print("INNER-FRAME-OK")
} else {
    print("INNER-FRAME-MISSING: " + frame)
    sys.exit(1)
}
