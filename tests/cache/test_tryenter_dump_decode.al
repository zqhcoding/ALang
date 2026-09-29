#!al
# Guard: the human-readable bytecode dump must decode Inst_TryEnter with the
# packing the compiler actually emits. CompileTry packs the TryEnter operand
# as (catchPc << 32) | catchVarIndex (compiler.cc), but the dump decoder still
# uses the old 20-bit layout (bytecode_cache.cc), so a program with a typed
# catch displays catchPc=24576 where the real landing pad is pc=6.
#
# The cache round-trip itself is verbatim and unaffected; this is a
# display-only bug that misleads --dump-based debugging.
#
# Expected after fix: the dump reports the real catchPc for this program (6).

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

# Double quotes keep the -c snippet one argument on both POSIX sh and cmd.exe
# (single quotes are not quote characters for cmd.exe).
dump = os.popen(exe + " -c \"try { 1/0 } catch e : ZeroDivisionError { println(1) }\"", "r")
assert(dump.find("TryEnter") >= 0, "dump must contain a TryEnter line, got: " + dump)

# Real catch pc for this snippet is instruction 6; the old 20-bit decode
# displays (6 << 12) = 24576.
assert(dump.find("catchPc=6 ") >= 0 || dump.find("catchPc=6\n") >= 0,
       %"dump must show the real catchPc=6, TryEnter line decodes stale layout: {dump}")

<: "PASS: TryEnter dump decode"
