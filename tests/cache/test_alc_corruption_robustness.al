#!al
# Guard: a .alc file whose header is intact but whose payload is corrupted
# must never abort the interpreter and must never execute garbage bytecode;
# the loader must fall back to a clean recompile (SPEC 20.3: any validation
# failure invalidates the cache and recompiles).
#
# Root cause (verified on macOS arm64, release build): the cache validator
# only checks the SOURCE file (mtime, size, content hash) against the header;
# the cache payload itself carries no integrity check. With the source
# unchanged, a payload-corrupted .alc passes validation and is loaded:
#   - truncated to half: ReadVarint failures are logged-not-thrown
#     (bytecode_cache.cc), Load succeeds with a broken codes() vector, then
#     VM::Run throws "no executable code" which escapes main and reaches
#     std::terminate (SIGABRT, exit 134);
#   - bit-flipped payload: either the same abort, or the corrupted constant
#     pool executes and the user sees a misleading
#     "TypeError: unexpected constant type" attributed to their own source.
# Zero-length and garbage-header files fail the magic check and recover
# gracefully today; they pin the contract for those shapes.
#
# Expected after fix: every scenario below exits 0 with the program's real
# output (cache invalidated, recompiled, .alc rewritten).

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

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_corruption_" + str(os.pid()))
if fs.exists(scratch) {
  fs.removeTree(scratch)
}
fs.mkDir(scratch)

prog = path.join(scratch, "p.al")
fs.writeFile(prog, "println(\"corruption-probe-ok\")\n")

probeCmd = exe + " " + prog

# -- helpers -----------------------------------------------------------------
function RunProbe() {
  return os.popen(probeCmd, "r")
}

function AlcPath() {
  entries = fs.listDir(path.join(scratch, ".alc"))
  assert(len(entries) == 1, "expected exactly one .alc entry, got " + str(len(entries)))
  return path.join(scratch, ".alc", entries[0])
}

function AssertCleanRecovery(label) {
  out = RunProbe()
  assert(out.find("corruption-probe-ok") >= 0,
         %"{label}: interpreter must recover with correct output, got: {out}")
}

function FreshCache() {
  if fs.exists(path.join(scratch, ".alc")) {
    fs.removeTree(path.join(scratch, ".alc"))
  }
  out = RunProbe()
  assert(out.find("corruption-probe-ok") >= 0, "fresh-cache baseline must succeed")
  return fs.readBytes(AlcPath())
}

# data[i] <-> data[j] swap: deterministic payload corruption buildable from
# immutable bytes slices (an XOR flip needs a bytes-from-int constructor).
function SwapBytes(data, i, j) {
  return data[0:i] + data[j:j + 1] + data[i + 1:j] + data[i:i + 1] + data[j + 1:len(data)]
}

# -- 1..5 scenarios; module-level try/finally guarantees scratch cleanup ------
# (the RED guards abort mid-scenario on purpose, so cleanup must not depend
# on reaching the last line)
try {
  # 1. zero-length cache: magic check fails, graceful recovery
  data = FreshCache()
  fs.writeBytes(AlcPath(), bytes(""))
  AssertCleanRecovery("zero-length cache")

  # 2. truncated cache: header intact, payload cut -> currently SIGABRT
  data = FreshCache()
  half = int(len(data) / 2)
  fs.writeBytes(AlcPath(), data[0:half])
  AssertCleanRecovery("truncated cache")

  # 3. garbage header: magic check fails, graceful recovery
  fs.writeBytes(AlcPath(), bytes("GARBAGE-NOT-ALC-FORMAT-8888"))
  AssertCleanRecovery("garbage header cache")

  # 4. valid header, payload swapped mid-file
  data = FreshCache()
  n = len(data)
  assert(n > 200, "cache unexpectedly small: " + str(n))
  fs.writeBytes(AlcPath(), SwapBytes(data, int(n / 2), int(n / 2) + 4))
  AssertCleanRecovery("mid-payload swap")

  # 5. valid header, payload swapped near the string pool
  data = FreshCache()
  n = len(data)
  fs.writeBytes(AlcPath(), SwapBytes(data, int(3 * n / 4), int(3 * n / 4) + 4))
  AssertCleanRecovery("late-payload swap")
} finally {
  fs.removeTree(scratch)
}
<: "PASS: .alc corruption robustness"
