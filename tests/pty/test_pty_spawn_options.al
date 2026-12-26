#!al
# Guard: pty.spawn explicit env/clearEnv/cwd options on every platform. The
# child runs the interpreter itself (a real executable on all platforms) and
# reports its environment and working directory through the pty; a host
# secret set before the spawn must not leak into a cleared environment.
import fs
import os
import path
import pty
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
real = fs.realpath(scratch)

childPath = scratch + "/opts_child.al"
childScript = "import os\nprint(\"FOO=\" + os.getEnv(\"FOO\", \"MISSING\"))\n" +
              "print(\"SECRET=\" + os.getEnv(\"AL_TEST_SECRET\", \"\"))\nprint(\"CWD=\" + os.getCwd())\n"
fs.writeFile(childPath, childScript)

os.setEnv("AL_TEST_SECRET", "topsecret")
p = pty.spawn([bin, childPath], 24, 80, {"env": {"FOO": "bar"}, "clearEnv": true, "cwd": real,
                                         "newProcessGroup": true})
out = ""
for i : range(100) {
    chunk = p.read(300)
    out = out + chunk
    if out.find("CWD=") >= 0 {
        break
    }
}
p.close()
os.unsetEnv("AL_TEST_SECRET")

assert(out.find("FOO=bar") >= 0, "explicit env missing: " + out)
assert(out.find("SECRET=") >= 0 && out.find("topsecret") < 0, "host secret leaked into child env: " + out)
assert(out.find(real) >= 0, "cwd not applied: " + out)

# Without options the spawn still works (the no-option contract rides the
# rest of the pty suite; here the plain form runs the same child).
p2 = pty.spawn([bin, childPath], 24, 80)
out2 = ""
for i : range(100) {
    chunk = p2.read(300)
    out2 = out2 + chunk
    if out2.find("CWD=") >= 0 {
        break
    }
}
p2.close()
assert(out2.find("CWD=") >= 0, "plain spawn must run the child: " + out2)

fs.removeTree(scratch)
print("PASS pty spawn options")
