#!al
# LSP hover consistency: the declaration form (annotation, initializer
# inference, signature, import) plus the attached `#` doc-comment block
# , the stub-manifest answers (native module functions,
# builtin methods on typed receivers), and the row-scope heuristic.

import fs
import json
import lsp_client
import os
import time

# Stub manifests for the stdlib/native answers: generated once into a
# temp dir and exposed through ALS_STUBS_DIR (the server's first probe).
alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")
stubDir = lsp_client.tmpBase + "/als_hover_stubs_" + str(os.pid())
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

# The hover fixture: every scenario on its own line group.
FIXTURE_TEXT = "# Adds two numbers.\n" +
    "# See also: kMax.\n" +
    "function add(a, b) {\n" +
    "    return a + b\n" +
    "}\n" +
    "\n" +
    "# Unrelated comment.\n" +
    "\n" +
    "const kMax = 10\n" +
    "x : int = 3\n" +
    "y = 4.5\n" +
    "name = \"abc\" + \"def\"\n" +
    "big = [1, 2, 3]\n" +
    "import json\n" +
    "class Greeter {\n" +
    "    # The greeting prefix.\n" +
    "    prefix = \"hi\"\n" +
    "    function greet(who) {\n" +
    "        msg = \"hello \" + who\n" +
    "        return this.prefix + \" \" + msg\n" +
    "    }\n" +
    "}\n" +
    "function shadow() {\n" +
    "    x = 7\n" +
    "    return x\n" +
    "}\n" +
    "result = add(1, kMax)\n" +
    "s = \"abc\"\n" +
    "u = s.upper()\n" +
    "j = json.parse(\"{}\")\n"
WS = lsp_client.tmpBase + "/als_hover_ws_" + str(os.pid())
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

# (1-based line, 0-based byte col) of the first `word` on the line
# containing `marker`.
function PosOf(text, marker, word) {
    lines = text.split("\n")
    for i : range(lines.len) {
        ln = lines[i]
        c0 = ln.find(marker)
        if c0 < 0 {
            continue
        }
        cw = ln.find(word, c0)
        if cw < 0 {
            return void
        }
        return {"line": i + 1, "col": cw}
    }
    return void
}

function HoverAt(word, marker) {
    p = PosOf(src, marker, word)
    assert(p != void, "fixture anchor found for " + word + " @ " + marker)
    rid = c.req("textDocument/hover", {"textDocument": {"uri": uri},
        "position": {"line": p["line"] - 1, "character": p["col"]}})
    resp = c.waitResponse(rid, 5000)
    return resp.get("result")
}

function HoverValue(word, marker) {
    h = HoverAt(word, marker)
    if h == void {
        return void
    }
    return h.get("contents").get("value")
}

# Function reference: signature + attached doc block.
v = HoverValue("add", "result = add")
assert(v != void, "hover resolves add")
assert(v.startsWith("fn add(a, b)"), "add signature line, got: " + v)
assert(v.contains("Adds two numbers."), "add doc line 1")
assert(v.contains("See also: kMax."), "add doc line 2")

# Const with an inferred initializer: the doc block stays detached when a
# blank line separates it from the declaration.
v = HoverValue("kMax", "const kMax")
assert(v == "const kMax = int", "kMax shape without doc, got: " + v)

# Annotated declaration.
v = HoverValue("x", "x : int")
assert(v == "x: int", "annotated var, got: " + v)

# Inference: float / string concat / homogeneous list.
v = HoverValue("y", "y = 4.5")
assert(v == "y = float", "float infer, got: " + v)
v = HoverValue("name", "name = \"abc\"")
assert(v == "name = str", "str infer, got: " + v)
v = HoverValue("big", "big = [1, 2, 3]")
assert(v == "big = list[int]", "list infer, got: " + v)

# Import: the module name itself.
v = HoverValue("json", "import json")
assert(v == "module json", "module import hover, got: " + v)

# Class attribute: container note + its own doc block.
v = HoverValue("prefix", "prefix = \"hi\"")
assert(v.startsWith("prefix = str  (in Greeter)"), "class attr shape, got: " + v)
assert(v.contains("The greeting prefix."), "class attr doc")

# Param hover: no doc block attaches (it shares the signature line).
v = HoverValue("who", "function greet(who)")
assert(v == "param who", "param hover, got: " + v)

# Row-scope heuristic: the local shadow wins inside its function, the
# module decl outside.
v = HoverValue("x", "return x")
assert(v == "x = int  (in shadow)", "local shadow wins, got: " + v)
v = HoverValue("x", "x : int")
assert(v == "x: int", "module decl self hover, got: " + v)

# Builtin method on a typed receiver (stub manifest).
v = HoverValue("upper", "s.upper()")
assert(v != void, "stub answers the builtin method")
assert(v.startsWith("method upper"), "method shape, got: " + v)
assert(v.contains("string"), "method receiver type, got: " + v)

# Native module function through the import (stub manifest signature).
v = HoverValue("parse", "json.parse")
assert(v != void, "stub answers the module function")
assert(v.startsWith("fn parse("), "module fn shape, got: " + v)
assert(v.contains("json"), "module container, got: " + v)

# Call-result initializer names the callee.
v = HoverValue("j", "j = json.parse")
assert(v == "j = parse()", "call infer, got: " + v)

# The hover range covers the identifier.
h = HoverAt("upper", "s.upper()")
p = PosOf(src, "s.upper()", "upper")
rng = h.get("range")
assert(rng.get("start").get("line") == p["line"] - 1, "hover range line")
assert(rng.get("start").get("character") == p["col"], "hover range start col")
assert(rng.get("end").get("character") == p["col"] + 5, "hover range end col")

# Nothing under the cursor -> null.
rid = c.req("textDocument/hover", {"textDocument": {"uri": uri},
    "position": {"line": 5, "character": 0}})
resp = c.waitResponse(rid, 5000)
assert(resp.get("result") == void, "blank line hovers null")

c.notify("exit", {})
c.p.wait()

try {
    fs.removeTree(WS)
    fs.removeTree(stubDir)
} catch e {
}

<: "PASS: lsp hover"
