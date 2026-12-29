#!al
# Mirror of the SPEC 20.12 managed-process paragraph for shell commands: a
# shell command is a managed process. A governed run records the command's
# pid in its process_spawn event and hands the command only the host
# variables the run may read; a granted variable reaches it, and a run
# without a policy keeps the full inheritance.
import fs
import os
import path
import sys

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
secret = "mirror-secret-91ab"
listing = "env"
if sys.platform == "windows" {
    listing = "set"
}
child = scratch + "/shell_env.al"
fs.writeFile(child, "import os\nos.system(\"" + listing + " > " + real + "/listing.txt\")\nprint(\"CHILD-DONE\")\n")

function Run(flags) {
    return os.popen("\"" + bin + "\" " + flags + " --event-fd=1 --bytecode-cache=disable \"" + child + "\" 2>&1")
}

os.setEnv("AL_MIRROR_SECRET", secret)
denied = Run("--permission --allow-run")
assert(denied.find("CHILD-DONE") >= 0, "the governed shell child did not finish: " + denied)
assert(denied.find("\"type\":\"process_spawn\"") >= 0 && denied.find("\"pid\":") >= 0,
       "a shell command must record a process_spawn event with its pid: " + denied)
deniedListing = fs.readFile(real + "/listing.txt")
assert(deniedListing.find(secret) < 0, "a governed shell command inherited a withheld host variable")

fs.removeFile(real + "/listing.txt")
granted = Run("--permission --allow-run --allow-env=AL_MIRROR_SECRET")
assert(granted.find("CHILD-DONE") >= 0, "the governed shell child did not finish: " + granted)
assert(fs.readFile(real + "/listing.txt").find(secret) >= 0, "a granted host variable must reach a governed shell command")

fs.removeFile(real + "/listing.txt")
plain = Run("")
assert(plain.find("CHILD-DONE") >= 0, "the ungoverned shell child did not finish: " + plain)
assert(fs.readFile(real + "/listing.txt").find(secret) >= 0, "a run without a policy keeps the full inheritance")
os.unsetEnv("AL_MIRROR_SECRET")

fs.removeTree(scratch)
print("PASS SPEC verification managed shell")
