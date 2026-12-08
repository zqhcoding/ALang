#!al
# als --gen-stubs consistency: the four manifests are produced, native
# module functions carry arity/argNames, intrinsics and builtin methods
# are listed.

import json
import lsp_client
import fs
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

outDir = lsp_client.tmpBase + "/als_gen_stubs_out"
if fs.exists(outDir) {
    fs.removeTree(outDir)
}
p = os.spawn([alsPath, "--gen-stubs", "--out", outDir])
deadline = time.monotonicMs() + 30000
while time.monotonicMs() < deadline && !p.exited() {
    time.sleep(0.05)
}
code = p.wait()
assert(code == 0, "gen-stubs exits 0, got " + str(code))

for f : ["modules.json", "stdlib.json", "intrinsics.json", "builtins.json"] {
    assert(fs.exists(outDir + "/" + f), "manifest produced: " + f)
}

# Native modules: the json module registers parse/stringify with arg names.
modules = json.loads(fs.readFile(outDir + "/modules.json"))
sawJson = false
for m : modules {
    if m.get("name") == "json" {
        sawJson = true
        funcNames = []
        for fn : m.get("functions") {
            funcNames.append(fn.get("name"))
        }
        assert(funcNames.contains("parse"), "json.parse registered")
        assert(funcNames.contains("stringify"), "json.stringify registered")
        for fn : m.get("functions") {
            if fn.get("name") == "parse" {
                assert(fn.get("argCount") == 2, "parse arity")
                assert(fn.get("argNames").len == 2, "parse argNames")
                assert(fn.get("argNames")[0] == "text", "parse first argName")
            }
        }
    }
}
assert(sawJson, "json native module present in modules.json")

# Intrinsics: the shared compiler list.
intrinsics = json.loads(fs.readFile(outDir + "/intrinsics.json"))
names = intrinsics.get("names")
assert(names.contains("print"), "print intrinsic listed")
assert(names.contains("len"), "len intrinsic listed")
assert(names.contains("type"), "type intrinsic listed")

# Builtin methods per value type.
builtins = json.loads(fs.readFile(outDir + "/builtins.json"))
assert(builtins.get("string").contains("find"), "string.find listed")
assert(builtins.get("list").contains("append"), "list.append listed")
assert(builtins.get("dict").contains("get"), "dict.get listed")
assert(builtins.get("set").contains("add"), "set.add listed")
assert(builtins.get("bytes").contains("decode"), "bytes.decode listed")

# Stdlib source modules: logging parses into function stubs.
stdlib = json.loads(fs.readFile(outDir + "/stdlib.json"))
sawLogging = false
for m : stdlib {
    if m.get("name") == "logging" {
        sawLogging = true
        assert(m.get("functions") != void, "logging functions listed")
    }
}
assert(sawLogging, "logging source module present in stdlib.json")

fs.removeTree(outDir)

<: "PASS: als --gen-stubs"
