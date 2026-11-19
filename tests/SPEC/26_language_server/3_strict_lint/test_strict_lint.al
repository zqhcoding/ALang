#!al
# SPEC 26.3.1: --check --strict emits WARNING diagnostics for the three lint
# families and stays silent without --strict.
import fs
import os
import sys
import path

als = path.dirName(sys.executable) + "/als"
fixture = "strict_lint_tmp.al"
fs.writeFile(fixture, "import fs\nimport os\n\ndef snake_fn(a) {\n  return a\n}\n\ndef snake_fn(b) {\n  return b\n}\n\nprint(snake_fn(1))\n")

r = os.popen(als + " --check " + fixture + " --strict 2>&1")
assert(r.find("\"severity\":\"warning\"") >= 0, "strict must emit warnings: " + r)
assert(r.find("defined more than once") >= 0, "duplicate-def warning missing")
assert(r.find("PascalCase") >= 0, "snake_case warning missing")
assert(r.find("never used") >= 0, "unused-import warning missing")

r = os.popen(als + " --check " + fixture)
assert(r.find("warning") < 0, "without --strict lint stays silent: " + r)

fs.removeFile(fixture)
<: "PASS: strict lint"
