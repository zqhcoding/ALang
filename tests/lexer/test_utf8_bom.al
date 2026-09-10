#!al
# Regression guard: UTF-8 BOM at file start.
#
# SPEC §17.5 declares the source encoding UTF-8 with a leading BOM (EF BB BF)
# skipped by the lexer — mirroring fs.readFile's documented BOM stripping and
# the VM stdin path (StripStdinBom, lang/c/vm/vm.cc). The lexer currently
# rejects a BOM'd file with "unrecognized character" at 1:1 (ReadLine,
# lang/c/lexer/lexer.cc:364-388, does not skip the preamble).
#
# This file literally begins with the 3 BOM bytes; the guard runs (exit 0)
# once the lexer skips them.

x = 1
assert(x == 1)
<: "bom PASS"
