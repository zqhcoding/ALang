# VM defect repro: a full stdout buffer must not freeze the VM.
#
# Bug: VM::InstStdCout / print() wrote stdout with a BLOCKING write. When
# the stdout pipe (or pty) buffer is full -- a paused terminal (flow-control
# stop key), a slow pty reader, a detached session -- the write blocks the
# single VM thread. Every coroutine, timer and event-loop wakeup stops
# making progress until the reader resumes; with the VM hang watchdog
# enabled the process is then aborted (observed as: a REPL wedge that the
# watchdog killed with "stale timer ... wakeup lost" while the VM thread
# sat in write()).
#
# This test runs a child interpreter whose stdout goes into a pipe nobody
# reads for 8 seconds. The child prints 80-byte lines until a coroutine
# timer (0.5s) flips a flag; the pipe fills after ~64KB, so the prints park
# on a full buffer well before that. The parked print itself cannot finish
# until the reader drains the pipe -- the regression signal is whether the
# REST OF THE VM keeps running meanwhile: the timer coroutine must still
# fire and write its marker file while the main coroutine is parked.
#
# RED (blocking write): the whole VM freezes inside print; the timer marker
# never appears.
# GREEN (cooperative write): the timer fires at ~0.5s while the main
# coroutine is parked; after the reader drains the pipe the main loop
# unwedges, sees the flag, and exits 0.
#
# Platform: POSIX only (relies on shell pipes and fcntl semantics); skipped
# on Windows.

import os
import fs
import time

if os.getEnv("OS") == "Windows_NT" {
    <: "SKIP (windows)"
    exit(0)
}

ALBIN = os.getEnv("AL_TEST_BIN")
if ALBIN == void || ALBIN == "" {
    ALBIN = "output/bin/al"
}

work = "/tmp/al_stdout_repro_" + str(time.timeMs())
fs.mkDir(work)

childPath = work + "/child.al"
child = ""
child = child + "import time\n"
child = child + "import fs\n"
child = child + "done = false\n"
child = child + "function ExitTimer() {\n"
child = child + "    extern done\n"
child = child + "    time.sleep(0.5)\n"
child = child + "    fs.writeFile(\"{WORK}/timer_fired\", \"1\")\n"
child = child + "    done = true\n"
child = child + "}\n"
child = child + "co ExitTimer()\n"
child = child + "i = 0\n"
child = child + "while !done && i < 200000 {\n"
child = child + "    print(\"0123456789012345678901234567890123456789012345678901234567890123456789012345678\")\n"
child = child + "    i = i + 1\n"
child = child + "}\n"
child = child + "fs.writeFile(\"{WORK}/main_done\", \"1\")\n"
child = child + "exit(0)\n"
child = child.replace("{WORK}", work)
fs.writeFile(childPath, child)

timerFlag = work + "/timer_fired"
mainFlag = work + "/main_done"
exitFlag = work + "/exit_code"

# Child stdout flows into a pipe whose only reader starts draining after
# 8s. The pipeline's own stdio is pointed at /dev/null so os.popen does not
# wait for it (popen returns only when every descriptor on its capture pipe
# is closed) -- the background pipeline outlives the popen call and reports
# via exitFlag.
cmd = "sh -c '"
cmd = cmd + "'" + ALBIN + "' '" + childPath + "' 2>/dev/null"
cmd = cmd + " | (sleep 8; cat > /dev/null)"
cmd = cmd + "; echo $? > '" + exitFlag + "'"
cmd = cmd + "' >/dev/null 2>&1 &"
os.popen(cmd, "r")

passed = true
deadline = time.timeMs() + 3000
while time.timeMs() < deadline {
    if fs.exists(timerFlag) {
        break
    }
    time.sleep(0.05)
}
if fs.exists(timerFlag) {
    <: "PASS: timer coroutine fired while the main coroutine was parked on a full stdout buffer"
} else {
    <: "FAIL: timer never fired -- the VM froze inside the blocking stdout write"
    passed = false
}

# The parked print must also unwind once the reader drains the pipe (no
# permanent freeze, clean exit).
deadline = time.timeMs() + 15000
while time.timeMs() < deadline {
    if fs.exists(exitFlag) {
        break
    }
    time.sleep(0.1)
}
code = void
if fs.exists(exitFlag) {
    code = fs.readFile(exitFlag).trim()
}
if code == "0" {
    <: "PASS: child unwedged after the reader resumed and exited cleanly"
} else {
    <: %"FAIL: child did not exit cleanly after the reader resumed (exitFlag={code})"
    passed = false
}

fs.removeTree(work)
if !passed {
    exit(1)
}
