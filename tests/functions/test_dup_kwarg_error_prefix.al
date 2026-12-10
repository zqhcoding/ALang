#!al
# Guard: duplicate keyword arguments report with an error prefix. The
# behavior was always fatal (exit 1); the "warning:" prefix mislabeled a
# compile error as a diagnostic. Runs the shape as a subprocess because the
# rejection is a fatal compile error.
import os
import sys

ALBIN = void
ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

out = os.popen("\"" + ALBIN + "\" --code \"Foo = function(a) { return a } t = Foo(a=1, a=2)\"" + " 2>&1", "r")
assert(out.contains("error: duplicate keyword argument"), "dup kwarg must carry the error prefix, got:\n" + out)
assert(!out.contains("warning: duplicate"), "the stale warning prefix must be gone")

<: "test_dup_kwarg_error_prefix: PASS"
