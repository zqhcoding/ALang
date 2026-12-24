#!al
# Guard: OnShutdown runs the registered callbacks once when the VM shuts
# down, last registered first, and a cancelled registration does not run.
# The callbacks run after the script ends, so a child process registers
# them and this test reads the file the child wrote.

import api_probe_mod
import fs
import os
import path
import sys

isWin = os.uname().get("sysname", "").contains("Win")
binName = isWin ? "al.exe" : "al"
alPath = ""
for cand : ["output/bin/" + binName, "../output/bin/" + binName, "../../output/bin/" + binName] {
  if fs.exists(cand) {
    alPath = cand
    break
  }
}
assert(alPath != "", "al runtime not found relative to the working directory")

tmpBase = "/tmp"
if isWin {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" {
    tmpBase = "C:\\Windows\\Temp"
  }
}
target = tmpBase + "/alang_shutdown_callback_guard.txt"
if fs.exists(target) {
  fs.removeFile(target)
}

# The child script sits next to this test, whatever the working directory is.
childScript = path.join(path.dirName(sys.argv[0]), "shutdown_callback_child.al")
child = os.spawn([alPath, childScript, target])
exitCode = child.wait()
assert(exitCode == 0, %"the child that registers the callbacks exits cleanly, got: {exitCode}")

# Windows text-mode writes end lines with CRLF, so normalize before splitting.
lines = fs.readFile(target).replace("\r\n", "\n").rstrip("\n").split("\n")
assert(len(lines) == 2, %"two callbacks remain registered, got: {len(lines)}")
assert(lines[0] == "second", %"the last registered callback runs first, got: {lines[0]}")
assert(lines[1] == "first", %"the first registered callback runs last, got: {lines[1]}")
fs.removeFile(target)

<: "PASS: OnShutdown runs the remaining callbacks last registered first"
