#!al
import fs
import os
import sys
okPath = sys.argv[1]
denyPath = sys.argv[2]
roProbePath = sys.argv[3]
report = ""

# The application directory is read-only under the sandbox.
try {
    fs.writeFile(roProbePath, "x")
    report += "RO-WRITTEN\n"
} catch e {
    report += "RO-DENIED\n"
}

# A denied path is neither writable nor readable.
try {
    fs.writeFile(denyPath, "denied")
    report += "DENY-WRITTEN\n"
} catch e {
    report += "DENY-WRITE-BLOCKED\n"
}
try {
    fs.readFile(denyPath)
    report += "DENY-READABLE\n"
} catch e {
    report += "DENY-READ-BLOCKED\n"
}

# A child process runs inside the same sandbox: it can use the allowed
# path but not the denied one.
if sys.platform == "windows" {
    os.system("cmd.exe /c echo child > \"" + okPath + ".child\"")
} else {
    os.system("/bin/sh -c 'echo x > \"" + denyPath + "\"; echo child > \"" + okPath + ".child\"'")
}

fs.writeFile(okPath, "ok\n" + report)
print("sandbox-child-ok")
