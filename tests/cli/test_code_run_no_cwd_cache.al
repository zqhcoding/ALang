#!al
# Guard: a `--code` run must not write bytecode caches into the process cwd.
# Code-string runs have no entry directory, so the module caches used to
# land in "." and drift with wherever the command happened to run.
import os
import sys
import fs

if os.getEnv("AL_TEST_ON_WINDOWS", "") != "" {
    <: "SKIP windows path layout differs\n"
}

SCRATCH = "/tmp/alang_cli_code_nocache_guard"
if sys.platform == "windows" {
    SCRATCH = os.getEnv("TEMP", ".").replace("\\", "/") + "/alang_cli_code_nocache_guard"
}
CHILD = SCRATCH + "/codecache_child.al"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(CHILD, "cache_guard_marker = 41\n")

ALBIN = os.getEnv("AL_BIN", "output/bin/al")
if !ALBIN.startsWith("/") {
    ALBIN = os.getCwd() + "/" + ALBIN
}
DEVNULL = sys.platform == "windows" ? "NUL" : "/dev/null"
# cmd's cd needs /d to leave the current drive; without it the && chain
# keeps running from the repo drive and the cwd-module import fails.
cdCmd = sys.platform == "windows" ? "cd /d \"" + SCRATCH + "\"" : "cd \"" + SCRATCH + "\""

rc = os.system(cdCmd + " && \"" + ALBIN + "\" --code \"import codecache_child\" > " + DEVNULL + " 2>&1")
assert(rc == 0, %"the --code run must resolve the cwd module and succeed, rc={rc}")

listing = fs.listDir(SCRATCH)
for entry : listing {
    assert(!entry.contains(".alc"), %"no .alc cache may land in the cwd of a --code run, saw {entry}")
}

assert(rc == 0 && len(listing) == 1, %"only the child module file remains, saw {str(listing)}")
<: "PASS code run leaves no cwd cache\n"
