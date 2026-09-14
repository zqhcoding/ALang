#!al
# Regression guard: `< /dev/null` (non-tty character-device stdin) parked
# all four read paths forever — kqueue accepts the char-device registration
# but such descriptors never deliver an EOF edge, so the coroutine parked in
# kevent() (all four probes rc=124 before the fix). StdinReadsSync now
# routes regular files AND non-tty char devices to the synchronous read,
# which reaches EOF immediately: readRaw/readLine/input map EOF to void and
# the typed `>:` slot read raises the catchable EOFError.
#
# POSIX only: Windows routes NUL-device stdin through PollStdinOnce, which
# already delivers data and the EOF sentinel.
import os
import fs
import sys

if sys.platform == "windows" {
  <: "SKIP: POSIX-only test (devnull char-device stdin)"
  exit(0)
}

function expect(cond, msg) {
    if not cond {
        <: "FAIL: " + msg
        assert(false)
    }
}

alBinary = os.getEnv("AL_TEST_BIN")
expect(alBinary != void && alBinary.len > 0, "AL_TEST_BIN env not set")

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = "/tmp"
}
childPath = tmpDir + "/_al_devnull_stdin_child.al"
childScript = "#!al\n"
childScript = childScript + "x = readRaw(1)\n"
childScript = childScript + "<: \"A=\" + str(x == void)\n"
childScript = childScript + "y = readLine()\n"
childScript = childScript + "<: \"B=\" + str(y == void)\n"
childScript = childScript + "z = input()\n"
childScript = childScript + "<: \"C=\" + str(z == void)\n"
childScript = childScript + "try {\n"
childScript = childScript + "    w : int = 0\n"
childScript = childScript + "    w >: int\n"
childScript = childScript + "    <: \"D=no-throw\"\n"
childScript = childScript + "} catch e {\n"
childScript = childScript + "    <: \"D=throws\"\n"
childScript = childScript + "}\n"
fs.writeFile(childPath, childScript)

# stdin redirected from the char device; a pre-fix child parks in kevent()
# forever and the suite timeout fails the test.
output = ""
popenFailed = false
try {
    output = os.popen(alBinary + " " + childPath + " < /dev/null", "r")
} catch e {
    popenFailed = true
    <: "popen error: " + str(e)
}
fs.removeFile(childPath)

expect(not popenFailed, "child process failed: " + output)
expect(output.contains("A=true"), "readRaw at EOF must map to void, got: " + output)
expect(output.contains("B=true"), "readLine at EOF must map to void, got: " + output)
expect(output.contains("C=true"), "input at EOF must map to void, got: " + output)
expect(output.contains("D=throws"), "typed >: read at EOF must raise a catchable EOFError, got: " + output)
<: "ok"
