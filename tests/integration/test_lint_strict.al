#!al
# als --check --strict lint contract: duplicate top-level definitions,
# snake_case user identifiers, and unused imports produce WARNING-severity
# JSON diagnostics; without --strict they stay silent.
import fs
import os
import cli_run_util
import path

alBin = cli_run_util.SysExec()
dir = cli_run_util.EntryDir()
# The als binary sits next to al (bin/al -> bin/als); swap the basename only.
# str.replace is strictly two-argument (no count parameter), and the basename
# carries exactly one "al" occurrence in both spellings ("al", "al.exe").
alsBin = path.dirName(alBin) + "/" + path.baseName(alBin).replace("al", "als")

lintFile = dir + "/lint_strict_fixture.al"
fs.writeFile(lintFile, "import fs\nimport os\n\ndef snake_fn(a) {\n  return a\n}\n\ndef snake_fn(b) {\n  return b\n}\n\nprint(snake_fn(1))\n")

r = os.popen(alsBin + " --check " + lintFile + " --strict")
assert(r.find("\"severity\":\"warning\"") >= 0, %"strict must emit warnings, got: {r}")
assert(r.find("defined more than once") >= 0, %"duplicate-def warning missing, got: {r}")
assert(r.find("PascalCase") >= 0, %"snake_case warning missing, got: {r}")
assert(r.find("never used") >= 0, %"unused-import warning missing, got: {r}")
assert(r.find("\"ok\"") < 0, %"check output is a bare JSON array, got: {r}")

r = os.popen(alsBin + " --check " + lintFile)
assert(r.find("warning") < 0, %"without --strict warnings stay silent, got: {r}")

fs.removeFile(lintFile)
print("PASS lint strict")
