#!al
# Manual demo of the reference permission broker: starts the broker, runs the
# same gated write twice (the broker allows one target and denies the other)
# and checks the interpreter's outcome. Prerequisites: BROKER_REF_BIN points
# at a built broker_reference binary (see README.md).
import fs
import os
import path
import sys

function EntryDir() {
    return path.dirName(sys.argv[0])
}

broker = os.getEnv("BROKER_REF_BIN", "")
assert(broker != "", "set BROKER_REF_BIN to the built broker_reference binary")
assert(sys.platform != "windows", "the reference broker speaks the POSIX transport only")

bin = sys.executable
dir = EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
socketPath = real + "/broker.sock"
okTarget = real + "/allowed.txt"
denyTarget = real + "/denied.txt"
probe = dir + "/broker_probe.al"
fs.writeFile(probe, "import fs\nimport sys\ntry {\n    fs.writeFile(sys.argv[1], \"x\")\n    print(\"WROTE\")\n} catch e {\n    print(\"DENIED\")\n}\n")

h = os.spawnProcess(broker, [socketPath, "--max-connections", "2", "--deny", "fs.write", denyTarget],
                    {"clearEnv": true})
assert(h.pid() > 0, "the broker did not start")

flags = "--permission --allow-fs=" + real + " --permission-broker=" + socketPath
first = os.popen("\"" + bin + "\" " + flags + " \"" + probe + "\" \"" + okTarget + "\" 2>&1")
second = os.popen("\"" + bin + "\" " + flags + " \"" + probe + "\" \"" + denyTarget + "\" 2>&1")
assert(first.find("WROTE") >= 0, "the allowed write did not go through: " + first)
assert(second.find("DENIED") >= 0, "the denied write was not refused: " + second)
assert(fs.exists(okTarget), "the allowed target was not written")
assert(!fs.exists(denyTarget), "the denied target was written")
assert(h.wait() == 0, "the broker did not exit cleanly after its two connections")
fs.removeTree(scratch)
print("PASS broker reference demo")
