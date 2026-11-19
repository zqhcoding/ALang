#!al
# SPEC 26 (als): --gen-stubs produces the four JSON manifests and --llm
# additionally writes llm_context.md (canonical style + traps + API surface).
import fs
import os
import sys
import path

als = path.dirName(sys.executable) + "/als"
outDir = "gen_stubs_tmp"

r = os.popen(als + " --gen-stubs --out " + outDir + " --llm 2>&1")
assert(fs.exists(outDir + "/modules.json"), "modules.json missing")
assert(fs.exists(outDir + "/stdlib.json"), "stdlib.json missing")
assert(fs.exists(outDir + "/intrinsics.json"), "intrinsics.json missing")
assert(fs.exists(outDir + "/builtins.json"), "builtins.json missing")
assert(fs.exists(outDir + "/llm_context.md"), "llm_context.md missing")
bundle = fs.readFile(outDir + "/llm_context.md")
assert(bundle.find("Canonical style") >= 0, "canonical style section missing")
assert(bundle.find("Hallucination traps") >= 0, "traps section missing")
assert(bundle.find("for x : arr") >= 0, "for-in trap missing")
assert(bundle.find("Exception hierarchy") >= 0, "exception section missing")
assert(bundle.find("fs: open readFile") >= 0, "module function list missing")
assert(bundle.find("__finalize") < 0, "internal __-prefixed entries must be filtered")

fs.removeTree(outDir)
<: "PASS: gen-stubs --llm bundle"
