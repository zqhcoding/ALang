#!al
# Stream-target regression suite for _StreamHandler and the never-crash
# emit contract. The default console sink is stderr -- stdout is the render
# channel of fullscreen TUI apps, so records from an unconfigured logger
# must never land there. Stream routing is only observable from outside the
# process, so the child scenarios run a second interpreter with stdout and
# stderr redirected to separate files and assert on the file contents.

import fs
import logging
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
  binName = "al.exe"
}
# run.sh exports AL_TEST_BIN; a direct single-file run derives the path from
# the script location (tests/logging/<file>.al -> repo root -> output/bin).
exe = os.getEnv("AL_TEST_BIN", "")
if exe == "" {
  exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin", binName)
}
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_stream_" + str(os.pid()))
if fs.exists(scratch) {
  fs.removeTree(scratch)
}
fs.mkDir(scratch)

# Runs one child script with stdout/stderr redirected to separate files and
# returns [exitCode, stdoutText, stderrText].
function RunSplit(progText) {
  prog = path.join(scratch, "child_" + str(os.pid()) + "_" + str(fs.listDir(scratch).len) + ".al")
  fs.writeFile(prog, progText)
  outP = prog + ".out"
  errP = prog + ".err"
  rc = os.system(exe + " " + prog + " 1>" + outP + " 2>" + errP)
  return [rc, fs.readFile(outP), fs.readFile(errP)]
}

try {
  # -- 1. default root logger: WARNING+ go to stderr, stdout stays clean -----
  r1 = RunSplit("import logging\n" +
                "logging.warning(\"warn-line-1\")\n" +
                "logging.error(\"error-line-1\")\n")
  assert(r1[0] == 0, "default-root scenario must exit 0, got " + str(r1[0]))
  assert(r1[1].find("warn-line-1") < 0 && r1[1].find("error-line-1") < 0,
         "unconfigured logger must not write stdout, got: " + r1[1])
  assert(r1[2].find("WARNING: warn-line-1") >= 0,
         "default root must route WARNING to stderr, got: " + r1[2])
  assert(r1[2].find("ERROR: error-line-1") >= 0,
         "default root must route ERROR to stderr, got: " + r1[2])

  # -- 2. explicit stdout target via config("stdout") ------------------------
  r2 = RunSplit("import logging\n" +
                "h = logging.StreamHandler().config(\"stdout\")\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(h)\n" +
                "logging.warning(\"warn-line-2\")\n")
  assert(r2[0] == 0, "stdout-target scenario must exit 0, got " + str(r2[0]))
  assert(r2[1].find("WARNING: warn-line-2") >= 0,
         "config(\"stdout\") must route the record to stdout, got: " + r2[1])
  assert(r2[2].find("warn-line-2") < 0,
         "stdout-target record must not leak to stderr, got: " + r2[2])

  # -- 3. lastResort: no handler anywhere -> WARNING+ land on stderr ---------
  r3 = RunSplit("import logging\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "logging.error(\"error-line-3\")\n")
  assert(r3[0] == 0, "lastResort scenario must exit 0, got " + str(r3[0]))
  assert(r3[2].find("ERROR: error-line-3") >= 0,
         "lastResort must write the record to stderr, got: " + r3[2])
  assert(r3[1].find("error-line-3") < 0,
         "lastResort must not write stdout, got: " + r3[1])

  # -- 4. a broken file sink degrades to stderr and never crashes ------------
  doomedDir = path.join(scratch, "missing_dir_" + str(os.pid()))
  r4 = RunSplit("import logging\n" +
                "h = logging.FileHandler()\n" +
                "h.config(\"" + doomedDir + "/x.log\", \"a\")\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(h)\n" +
                "logging.error(\"error-line-4\")\n")
  assert(r4[0] == 0,
         "a failed file sink must not crash the app, exit=" + str(r4[0]))
  assert(r4[2].find("error-line-4") >= 0,
         "a failed file sink must degrade the record to stderr, got: " + r4[2])
  assert(r4[1].find("error-line-4") < 0,
         "a failed file sink must not write stdout, got: " + r4[1])

  # -- 5. in-process: a broken formatter degrades to the default shape -------
  class BoomFormatter {
    method format(record) {
      throw Exception("formatter exploded")
      return ""
    }
  }
  h5 = logging.StreamHandler()
  h5.setFormatter(BoomFormatter())
  rec5 = {
    "name": "t", "level": 30, "levelname": "WARNING",
    "message": "plain-fallback", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
  }
  h5.handle(rec5)
  assert(rec5["formatted"] == "WARNING: plain-fallback",
         "a broken formatter must fall back to the default shape, got: " +
         str(rec5["formatted"]))

  # -- 6. an empty config argument keeps the default stderr routing ---------
  r6 = RunSplit("import logging\n" +
                "h = logging.StreamHandler().config(\"\")\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(h)\n" +
                "logging.error(\"error-line-6\")\n")
  assert(r6[0] == 0, "empty-config scenario must exit 0, got " + str(r6[0]))
  assert(r6[2].find("ERROR: error-line-6") >= 0,
         "an empty config argument must keep the stderr default, got: " + r6[2])
  assert(r6[1].find("error-line-6") < 0,
         "an empty config argument must not route to stdout, got: " + r6[1])

  <: "PASS: stream target tests\n"
} finally {
  if fs.exists(scratch) {
    fs.removeTree(scratch)
  }
}
