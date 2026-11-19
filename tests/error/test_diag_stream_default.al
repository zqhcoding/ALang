#!al
# Diagnostic stream contract: diagnostics render on STDERR by default (the
# script's stdout is program data), so an os.popen (stdout-only) capture of a
# failing child contains no [AL3001] render, while the 2>&1 combined capture
# does. --stdout-diagnostics retargets the stream for legacy pipelines.
import os
import sys
import path

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/diag_stream_child.al"

# 1. Default: stderr carries the render; stdout-only capture is clean.
r = os.popen(%"{bin} {child}")
assert(r.find("[AL3001]") < 0 && r.find("ZeroDivisionError") < 0, %"stdout must be clean, got: {r}")
r = os.popen(%"{bin} {child} 2>&1")
assert(r.find("[AL3001]") >= 0 && r.find("ZeroDivisionError") >= 0, %"combined capture must carry the render, got: {r}")

# 2. Transition valve: --stdout-diagnostics puts the render back on stdout.
r = os.popen(%"{bin} --stdout-diagnostics {child}")
assert(r.find("[AL3001]") >= 0 && r.find("ZeroDivisionError") >= 0, %"valve must retarget to stdout, got: {r}")

print("PASS diag stream default")
