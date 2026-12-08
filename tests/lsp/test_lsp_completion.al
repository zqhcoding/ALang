#!al
# LSP completion consistency: the context families (default scope with
# in-scope locals first, member access through imports and typed
# receivers, `this.` members, type annotations, imports), the heuristic
# sortText ordering, snippet items, and the manifest answers.

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")
stubDir = lsp_client.tmpBase + "/als_comp_stubs_" + str(os.pid())
if fs.exists(stubDir) {
    fs.removeTree(stubDir)
}
gp = os.spawn([alsPath, "--gen-stubs", "--out", stubDir])
deadline = time.monotonicMs() + 30000
while time.monotonicMs() < deadline && !gp.exited() {
    time.sleep(0.05)
}
assert(gp.wait() == 0, "gen-stubs exits 0")
os.setEnv("ALS_STUBS_DIR", stubDir)

FIXTURE_TEXT = "# Adds two numbers.\n" +
    "function add(a, b) {\n" +
    "    local_sum = a + b\n" +
    "    return local_sum\n" +
    "}\n" +
    "\n" +
    "const kMax = 10\n" +
    "x : int = 3\n" +
    "import json\n" +
    "class Greeter {\n" +
    "    prefix = \"hi\"\n" +
    "    function greet(who) {\n" +
    "        return this.\n" +
    "    }\n" +
    "}\n" +
    "result = ad\n" +
    "s = \"abc\"\n" +
    "u = s.\n" +
    "j = json.\n" +
    "annotated : \n" +
    "mod = x\n"
WS = lsp_client.tmpBase + "/als_comp_ws_" + str(os.pid())
try {
    fs.removeTree(WS)
} catch e {
}
fs.mkDir(WS, true, false)
fs.writeFile(WS + "/fixture.al", FIXTURE_TEXT)

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}, "rootUri": lsp_client.fileUri(WS)})
c.waitResponse(id, 5000)
c.notify("initialized", {})

src = FIXTURE_TEXT
uri = lsp_client.fileUri(WS) + "/fixture.al"
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

# (1-based line, 0-based byte col) of the position right AFTER `marker`
# on its line.
function AfterOf(text, marker) {
    lines = text.split("\n")
    for i : range(lines.len) {
        ln = lines[i]
        c0 = ln.find(marker)
        if c0 >= 0 {
            return {"line": i + 1, "col": c0 + marker.byteLen}
        }
    }
    return void
}

function CompleteAfter(marker) {
    p = AfterOf(src, marker)
    assert(p != void, "fixture anchor found for " + marker)
    rid = c.req("textDocument/completion", {"textDocument": {"uri": uri},
        "position": {"line": p["line"] - 1, "character": p["col"]}})
    resp = c.waitResponse(rid, 5000)
    return resp.get("result")
}

function LabelsOf(listResult) {
    out = []
    for it : listResult.get("items") {
        out.append(it.get("label"))
    }
    return out
}

function DetailsOf(listResult, label) {
    for it : listResult.get("items") {
        if it.get("label") == label {
            return it.get("detail", "")
        }
    }
    return void
}

function RanksOf(listResult, label) {
    for it : listResult.get("items") {
        if it.get("label") == label {
            return it.get("sortText", "")
        }
    }
    return void
}

# Default scope after a partial word: the doc function matches the
# prefix and ranks before keywords.
r = CompleteAfter("result = ad")
labels = LabelsOf(r)
assert(labels.contains("add"), "doc fn offered, got: " + str(labels))
assert(labels.contains("return"), "keywords offered")
assert(labels.contains("kMax"), "module const offered")
assert(labels.contains("json"), "import offered")
assert(labels.contains("if"), "keyword if offered")
assert(labels.contains("local_sum") == false, "foreign locals stay out of scope")
addRank = RanksOf(r, "add")
kwRank = RanksOf(r, "pass")
assert(int(addRank[:1]) < int(kwRank[:1]), "prefix-boosted fn sorts before keywords")

# In-scope locals: from inside the function body the local completes on
# its prefix and ranks first.
rIn = CompleteAfter("return local_")
assert(LabelsOf(rIn).contains("local_sum"), "in-scope local offered")
localRank = RanksOf(rIn, "local_sum")
assert(localRank.startsWith("0"), "prefix-boosted local ranks first, got: " + localRank)

# Member access on a typed receiver: string methods from the manifest.
r2 = CompleteAfter("u = s.")
m2 = LabelsOf(r2)
assert(m2.contains("upper"), "string methods offered, got: " + str(m2))
assert(DetailsOf(r2, "upper") == "string method", "method detail")

# Member access on an import: the module's manifest functions.
r3 = CompleteAfter("j = json.")
m3 = LabelsOf(r3)
assert(m3.contains("parse"), "json.parse offered, got: " + str(m3))
assert(DetailsOf(r3, "parse").startsWith("fn parse("), "module fn detail carries the signature")

# `this.` members: the enclosing class's attr and method.
r4 = CompleteAfter("return this.")
m4 = LabelsOf(r4)
assert(m4.contains("prefix"), "this.attrs offered, got: " + str(m4))
assert(m4.contains("greet"), "this.methods offered")

# Type-annotation position: primitives plus the doc class.
r5 = CompleteAfter("annotated : ")
m5 = LabelsOf(r5)
assert(m5.contains("int"), "primitive type offered")
assert(m5.contains("Greeter"), "doc class offered as type")
assert(m5.contains("str"), "str primitive offered")

# Import position: manifest module names.
r6 = CompleteAfter("import json")
# Careful: the fixture import line itself ends at 'json'; the cursor sits
# after it, so the manifest list must contain json and fs.
m6 = LabelsOf(r6)
assert(m6.contains("fs"), "stdlib module offered, got: " + str(m6))
assert(m6.contains("json"), "native module offered")

# The default list carries snippet items for block constructs.
r7 = CompleteAfter("mod = ")
m7 = LabelsOf(r7)
assert(m7.contains("if"), "snippet if offered")
snippetDetail = DetailsOf(r7, "if")
assert(snippetDetail == "snippet", "if is a snippet item")
fmt = void
for it : r7.get("items") {
    if it.get("label") == "if" {
        fmt = it.get("insertTextFormat", 1)
    }
}
assert(fmt == 2, "snippet insertTextFormat")
assert(m7.contains("upper") == false, "bare scope does not offer methods")

c.notify("exit", {})
c.p.wait()

try {
    fs.removeTree(WS)
    fs.removeTree(stubDir)
} catch e {
}

<: "PASS: lsp completion"
