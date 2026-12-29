#!al
# Guard: an external SIGKILL or SIGTERM sent straight to the interpreter
# still reclaims its managed child processes on POSIX. A guardian process
# started with the first registration kills every registered process group
# once the interpreter is gone, whichever way it exited. Shell commands are
# managed children too: a governed run gives the command its own process
# group so the whole command tree goes with the run, and the command
# inherits only the host variables the run may read; a run without a policy
# keeps the full inheritance.
import fs
import os
import path
import sys
import time

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

function Alive(pid) {
    try {
        os.kill(pid, 0)
        return true
    } catch e {
        return false
    }
}

# Reads a pid the fixture records; polls until the file holds a number.
function WaitPid(file) {
    for i : range(100) {
        try {
            text = fs.readFile(file)
            pid = int(text.trim())
            if pid > 1 {
                return pid
            }
        } catch e {
            time.sleep(0.05)
        }
    }
    return 0
}

function Gone(pid) {
    for i : range(30) {
        if !Alive(pid) {
            return true
        }
        time.sleep(0.1)
    }
    return false
}

if sys.platform == "windows" {
    print("SKIP safety process guardian on Windows: job objects reclaim the tree there")
    sys.exit(0)
}

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
app = dir + "/guardian_app.al"

# 1) SIGKILL to the interpreter: a process started through os.spawnProcess
#    dies with the run.
pidFile = real + "/spawn.pid"
h = os.spawnProcess(bin, ["--permission", "--allow-run", app, "spawn", pidFile])
appPid = h.pid()
childPid = WaitPid(pidFile)
assert(childPid > 1, "the fixture did not record its child pid")
os.kill(appPid, 9)
h.wait()
assert(Gone(childPid), "a managed child outlived a SIGKILLed interpreter: pid " + str(childPid))

# 2) SIGTERM to the interpreter: same guarantee.
pidFile = real + "/spawn_term.pid"
h = os.spawnProcess(bin, ["--permission", "--allow-run", app, "spawn", pidFile])
appPid = h.pid()
childPid = WaitPid(pidFile)
assert(childPid > 1, "the fixture did not record its child pid")
os.kill(appPid, 15)
h.wait()
assert(Gone(childPid), "a managed child outlived a SIGTERMed interpreter: pid " + str(childPid))

# 3) A shell command of a governed run leads its own process group, and the
#    group dies with the SIGKILLed interpreter.
pidFile = real + "/shell.pid"
h = os.spawnProcess(bin, ["--permission", "--allow-run", app, "shell", pidFile])
appPid = h.pid()
childPid = WaitPid(pidFile)
assert(childPid > 1, "the shell fixture did not record the command pid")
os.kill(appPid, 9)
h.wait()
assert(Gone(childPid), "a governed shell command outlived a SIGKILLed interpreter: pid " + str(childPid))

# 4) A governed shell command inherits only the host variables the run may
#    read; a granted variable reaches it; a run without a policy keeps the
#    full inheritance.
secret = "guardian-secret-5d1c"
os.setEnv("AL_GUARDIAN_SECRET", secret)
function RunEnv(flags) {
    return os.popen("\"" + bin + "\" " + flags + " \"" + app + "\" env none " + secret + " 2>&1")
}
denied = RunEnv("--permission --allow-run")
assert(denied.find("GUARDIAN-ENV-DONE") >= 0, "the governed env fixture did not finish: " + denied)
assert(denied.find("SECRET-ABSENT") >= 0, "a governed shell command inherited a withheld host variable: " + denied)
granted = RunEnv("--permission --allow-run --allow-env=AL_GUARDIAN_SECRET")
assert(granted.find("SECRET-PRESENT") >= 0, "a granted host variable must reach a governed shell command: " + granted)
plain = RunEnv("")
assert(plain.find("SECRET-PRESENT") >= 0, "a run without a policy keeps the full inheritance: " + plain)
os.unsetEnv("AL_GUARDIAN_SECRET")

fs.removeTree(scratch)
print("PASS safety process guardian")
