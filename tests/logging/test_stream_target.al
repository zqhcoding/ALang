#!al
# Stream-target and emit-hardening regression suite for the logging module.
# The default console sink is stderr: stdout is the render channel of
# fullscreen TUI apps, so records from an unconfigured logger must never land
# there. Stream routing is only observable from outside the process, so the
# child scenarios run a second interpreter with stdout and stderr redirected
# to separate files and assert on the file contents.
#
# The scratch directory deliberately contains a space to exercise shell
# argument quoting on every platform.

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

scratch = path.join(path.dirName(sys.argv[0]), ".tmp stream " + str(os.pid()))
if fs.exists(scratch) {
  fs.removeTree(scratch)
}
fs.mkDir(scratch)

# Quote one shell argument. POSIX uses single quotes (with the standard
# '\'' escape for an embedded quote); cmd.exe uses double quotes.
function QuoteArg(s) {
  if sys.platform == "windows" {
    return "\"" + s + "\""
  }
  return "'" + s.replace("'", "'\\''") + "'"
}

# Interpreter paths are embedded in child source; forward slashes avoid
# backslash escape processing in ALang string literals on Windows.
function ChildPath(p) {
  if sys.platform == "windows" {
    return p.replace("\\", "/")
  }
  return p
}

# Runs one child script with stdout/stderr redirected to separate files and
# returns [exitCode, stdoutText, stderrText].
function RunSplit(progText) {
  seq = fs.listDir(scratch).len
  prog = path.join(scratch, "child_" + str(os.pid()) + "_" + str(seq) + ".al")
  fs.writeFile(prog, progText)
  outP = prog + ".out"
  errP = prog + ".err"
  cmd = QuoteArg(exe) + " " + QuoteArg(prog) + " 1>" + QuoteArg(outP) + " 2>" + QuoteArg(errP)
  rc = os.system(cmd)
  assert(fs.isFile(outP), "missing child stdout capture, cmd=" + cmd)
  assert(fs.isFile(errP), "missing child stderr capture, cmd=" + cmd)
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

  # -- 2a. explicit stdout target via the StreamHandler factory -------------
  r2a = RunSplit("import logging\n" +
                 "h = logging.StreamHandler(\"stdout\")\n" +
                 "root = logging.getLogger(\"\")\n" +
                 "root.clearHandlers()\n" +
                 "root.addHandler(h)\n" +
                 "logging.warning(\"warn-line-2a\")\n")
  assert(r2a[0] == 0, "stdout-factory scenario must exit 0, got " + str(r2a[0]))
  assert(r2a[1].find("WARNING: warn-line-2a") >= 0,
         "StreamHandler(\"stdout\") must route the record to stdout, got: " + r2a[1])
  assert(r2a[2].find("warn-line-2a") < 0,
         "stdout-target record must not leak to stderr, got: " + r2a[2])

  # -- 2b. explicit stdout target via config("stdout") ----------------------
  r2b = RunSplit("import logging\n" +
                 "h = logging.StreamHandler().config(\"stdout\")\n" +
                 "root = logging.getLogger(\"\")\n" +
                 "root.clearHandlers()\n" +
                 "root.addHandler(h)\n" +
                 "logging.warning(\"warn-line-2b\")\n")
  assert(r2b[0] == 0, "stdout-config scenario must exit 0, got " + str(r2b[0]))
  assert(r2b[1].find("WARNING: warn-line-2b") >= 0,
         "config(\"stdout\") must route the record to stdout, got: " + r2b[1])
  assert(r2b[2].find("warn-line-2b") < 0,
         "stdout-config record must not leak to stderr, got: " + r2b[2])

  # -- 3. lastResort: no handler anywhere -> ERROR lands on stderr ----------
  # The logger level is ERROR, so the old isEnabledFor(WARNING) gate would
  # have dropped this record; lastResort must decide by its own level.
  r3 = RunSplit("import logging\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.setLevel(logging.ERROR)\n" +
                "root.clearHandlers()\n" +
                "logging.error(\"error-line-3\")\n")
  assert(r3[0] == 0, "lastResort scenario must exit 0, got " + str(r3[0]))
  assert(r3[2].find("ERROR: error-line-3") >= 0,
         "lastResort must write the record to stderr, got: " + r3[2])
  assert(r3[1].find("error-line-3") < 0,
         "lastResort must not write stdout, got: " + r3[1])

  # -- 4. a broken file sink degrades to stderr and never crashes ------------
  # Two records: the cause diagnostic appears once, both records are mirrored.
  doomedDir = ChildPath(path.join(scratch, "missing dir " + str(os.pid())))
  r4 = RunSplit("import logging\n" +
                "h = logging.FileHandler()\n" +
                "h.config(\"" + doomedDir + "/x.log\", \"a\")\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(h)\n" +
                "logging.error(\"error-line-4a\")\n" +
                "logging.error(\"error-line-4b\")\n")
  assert(r4[0] == 0,
         "a failed file sink must not crash the app, exit=" + str(r4[0]))
  assert(r4[2].find("error-line-4a") >= 0 && r4[2].find("error-line-4b") >= 0,
         "a failed file sink must degrade every record to stderr, got: " + r4[2])
  assert(r4[2].split("sink failed").len == 2,
         "the sink-failure cause must be reported exactly once, got: " + r4[2])
  assert(r4[1].find("error-line-4") < 0,
         "a failed file sink must not write stdout, got: " + r4[1])

  # -- 5. a broken formatter degrades to the default shape -------------------
  r5 = RunSplit("import logging\n" +
                "class BoomFormatter {\n" +
                "  method format(record) {\n" +
                "    throw Exception(\"boom\")\n" +
                "  }\n" +
                "}\n" +
                "h = logging.StreamHandler()\n" +
                "h.setFormatter(BoomFormatter())\n" +
                "lg = logging.getLogger(\"fmtcase\")\n" +
                "lg.propagate = false\n" +
                "lg.addHandler(h)\n" +
                "lg.warning(\"plain-fallback\")\n")
  assert(r5[0] == 0, "formatter-failure scenario must exit 0, got " + str(r5[0]))
  assert(r5[2].find("formatter failed") >= 0,
         "a broken formatter must report its cause once, got: " + r5[2])
  assert(r5[2].find("[fmtcase] WARNING: plain-fallback") >= 0,
         "a broken formatter must fall back to the default shape, got: " + r5[2])
  assert(r5[1].find("plain-fallback") < 0,
         "the fallback record must not write stdout, got: " + r5[1])

  # -- 6. an empty config argument keeps the default stderr routing ----------
  r6 = RunSplit("import logging\n" +
                "root = logging.getLogger(\"\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(logging.StreamHandler().config(\"\"))\n" +
                "logging.error(\"empty-keep\")\n" +
                "root.clearHandlers()\n" +
                "root.addHandler(logging.StreamHandler().config(void))\n" +
                "logging.error(\"void-keep\")\n")
  assert(r6[0] == 0, "empty-config scenario must exit 0, got " + str(r6[0]))
  assert(r6[2].find("empty-keep") >= 0 && r6[2].find("void-keep") >= 0,
         "empty/void config must keep stderr routing, got: " + r6[2])
  assert(r6[1].find("empty-keep") < 0 && r6[1].find("void-keep") < 0,
         "empty/void config must not route to stdout, got: " + r6[1])

  # -- 7. invalid config / factory arguments throw --------------------------
  badValue = false
  try {
    logging.StreamHandler().config("bogus")
  } catch e : ValueError {
    badValue = true
  }
  assert(badValue, "config(\"bogus\") must raise ValueError")
  badType = false
  try {
    logging.StreamHandler(123)
  } catch e : TypeError {
    badType = true
  }
  assert(badType, "StreamHandler(123) must raise TypeError")

  # -- 8. basicConfig(stream="stdout") routes to stdout ---------------------
  r8 = RunSplit("import logging\n" +
                "logging.basicConfig(level=logging.INFO, stream=\"stdout\")\n" +
                "logging.info(\"cfg-stdout\")\n")
  assert(r8[0] == 0, "basicConfig stdout scenario must exit 0, got " + str(r8[0]))
  assert(r8[1].find("INFO: cfg-stdout") >= 0,
         "basicConfig(stream=\"stdout\") must route to stdout, got: " + r8[1])
  assert(r8[2].find("cfg-stdout") < 0,
         "basicConfig(stream=\"stdout\") must not leak to stderr, got: " + r8[2])

  # -- 9. basicConfig(level) defaults to stderr -----------------------------
  r9 = RunSplit("import logging\n" +
                "logging.basicConfig(logging.ERROR)\n" +
                "logging.error(\"cfg-default\")\n")
  assert(r9[0] == 0, "basicConfig default scenario must exit 0, got " + str(r9[0]))
  assert(r9[2].find("ERROR: cfg-default") >= 0,
         "basicConfig defaults must route to stderr, got: " + r9[2])
  assert(r9[1].find("cfg-default") < 0,
         "basicConfig defaults must not write stdout, got: " + r9[1])

  # -- 10. filename and stream are mutually exclusive -----------------------
  mutex = false
  try {
    logging.basicConfig(logging.INFO, void, void, path.join(scratch, "mutex.log"), "a", "stdout")
  } catch e : ValueError {
    mutex = true
  }
  assert(mutex, "basicConfig(filename, stream) must raise ValueError")

  # -- 11. an attached (but level-filtered) handler suppresses lastResort ---
  # CPython semantics: lastResort only fires when the chain has no handler.
  r11 = RunSplit("import logging\n" +
                 "root = logging.getLogger(\"\")\n" +
                 "root.setLevel(logging.ERROR)\n" +
                 "root.clearHandlers()\n" +
                 "h = logging.StreamHandler()\n" +
                 "h.setLevel(logging.CRITICAL)\n" +
                 "root.addHandler(h)\n" +
                 "logging.error(\"filtered-error\")\n")
  assert(r11[0] == 0, "filtered-handler scenario must exit 0, got " + str(r11[0]))
  assert(r11[1].find("filtered-error") < 0 && r11[2].find("filtered-error") < 0,
         "an attached handler must suppress lastResort, got stdout=" + r11[1] + " stderr=" + r11[2])

  # -- 12. a throwing custom handler must not kill the chain ----------------
  r12 = RunSplit("import logging\n" +
                 "class BadHandler {\n" +
                 "  method handle(record) {\n" +
                 "    throw Exception(\"bad handler\")\n" +
                 "  }\n" +
                 "}\n" +
                 "class MarkerHandler {\n" +
                 "  method handle(record) {\n" +
                 "    <: \"marker-seen\\n\"\n" +
                 "  }\n" +
                 "}\n" +
                 "root = logging.getLogger(\"\")\n" +
                 "root.clearHandlers()\n" +
                 "root.addHandler(BadHandler())\n" +
                 "root.addHandler(MarkerHandler())\n" +
                 "logging.error(\"custom-error\")\n")
  assert(r12[0] == 0, "a throwing custom handler must not crash, exit=" + str(r12[0]))
  assert(r12[2].find("handler failed") >= 0,
         "a throwing custom handler must be reported, got: " + r12[2])
  assert(r12[1].find("marker-seen") >= 0,
         "handlers after a throwing one must still run, got: " + r12[1])

  <: "PASS: stream target tests\n"
} finally {
  if fs.exists(scratch) {
    fs.removeTree(scratch)
  }
}
