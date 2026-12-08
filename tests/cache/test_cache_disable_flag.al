#!al
# Guard: --bytecode-cache=disable must take the interpreter entirely off the
# cache. Disabled runs write no .alc directory, read no stale entry, and
# therefore always reflect the current source text; the default run of the
# same program writes the cache entries.
import fs
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
  binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_disable_" + str(os.pid()))
if fs.exists(scratch) {
  fs.removeTree(scratch)
}
fs.mkDir(scratch)
fs.writeFile(scratch + "/helper.al", "function Label() {\n    return \"M1\"\n}\n")
fs.writeFile(scratch + "/app.al", "import helper\n<: helper.Label() + \"-OK\"")

failures = ""
try {
  disabledCmd = "\"" + exe + "\" --bytecode-cache=disable \"" + scratch + "/app.al\""
  out1 = os.popen(disabledCmd, "r")
  if out1.find("M1-OK") < 0 {
    failures += "the disabled-flag run broke, got: " + out1 + "; "
  }
  if fs.exists(path.join(scratch, ".alc")) {
    failures += "a disabled run must not write an .alc cache; "
  }

  # The default run writes the cache and must agree with the disabled run.
  out2 = os.popen("\"" + exe + "\" \"" + scratch + "/app.al\"", "r")
  if out2.find("M1-OK") < 0 {
    failures += "the default run broke, got: " + out2 + "; "
  }
  assert(fs.exists(path.join(scratch, ".alc")), "the default run must write the .alc cache")

  # Stale the cache: change the module source after the cache was built.
  # A disabled run ignores the cache and prints the new label; it must not
  # silently serve the old bytes.
  fs.writeFile(scratch + "/helper.al", "function Label() {\n    return \"M2\"\n}\n")
  out3 = os.popen(disabledCmd, "r")
  if out3.find("M2-OK") < 0 {
    failures += "a disabled run must reflect the new source over a stale cache, got: " + out3 + "; "
  }
  if out3.find("M1-OK") >= 0 {
    failures += "a disabled run leaked the stale cache output; "
  }

  # The enabled run still sees the stale entry until invalidation refreshes
  # it: after one more enabled run the cache must serve the new label too.
  out4 = os.popen("\"" + exe + "\" \"" + scratch + "/app.al\"", "r")
  if out4.find("M2-OK") < 0 {
    failures += "the enabled run after a source change must invalidate, got: " + out4 + "; "
  }
} finally {
  fs.removeTree(scratch)
}

assert(failures == "", failures)
<: "PASS: cache disable flag bypasses cache read and write"
