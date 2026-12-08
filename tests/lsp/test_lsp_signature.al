#!al
# LSP signatureHelp consistency: the enclosing call is found by a
# backward token walk (multi-line calls, nested calls, activeParameter
# by top-level comma count), and the callee resolves through the
# document declarations (fn/graph) first, then the stub manifests
# (native module functions, builtin methods).

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

stubDir = lsp_client.tmpBase + "/als_sig_stubs_" + str(os.pid())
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

# The signatureHelp fixture: document decls (fn/graph), a multi-line
# call, a nested call, and stub-backed callees.
FIXTURE_TEXT = "# Adds two numbers.\n" +
    "function add(a, b) {\n" +
    "    return a + b\n" +
    "}\n" +
    "\n" +
    "function outer(x) {\n" +
    "    return x\n" +
    "}\n" +
    "\n" +
    "graph flow(n) {\n" +
    "    return n\n" +
    "}\n" +
    "\n" +
    "const kMax = 10\n" +
    "result = add(1, kMax)\n" +
    "multi = add(\n" +
    "    1,\n" +
    "    2\n" +
    ")\n" +
    "nested = outer(add(1, 2))\n" +
    "g = flow(5)\n" +
    "s = \"abc\"\n" +
    "u = s.upper()\n" +
    "j = json.parse(\"{}\")\n" +
    "mystery(1, 2)\n"
WS = lsp_client.tmpBase + "/als_sig_ws_" + str(os.pid())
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

function SigAt(line1, col0) {
    rid = c.req("textDocument/signatureHelp", {"textDocument": {"uri": uri},
        "position": {"line": line1 - 1, "character": col0}})
    resp = c.waitResponse(rid, 5000)
    return resp.get("result")
}

function Check(line1, col0, name, wantLabel, wantActive) {
    r = SigAt(line1, col0)
    if wantLabel == void {
        assert(r == void, name + ": expect null, got " + json.stringify(r))
        return
    }
    assert(r != void, name + ": expect a result")
    sigs = r.get("signatures")
    assert(sigs.len == 1, name + ": one signature")
    label = sigs[0].get("label")
    assert(label == wantLabel, name + ": label, got: " + label)
    act = r.get("activeParameter")
    assert(act == wantActive, name + ": activeParameter, got: " + str(act))
}

# Line anchors (1-based).
L_ADD = 15       # result = add(1, kMax)
L_MULTI = 18     #     2        (inside the multi-line add call)
L_NESTED = 20    # nested = outer(add(1, 2))
L_GRAPH = 21     # g = flow(5)
L_METHOD = 23    # u = s.upper()
L_STUB = 24      # j = json.parse("{}")
L_UNKNOWN = 25   # mystery(1, 2)

# Document fn declaration: label and parameter label offsets.
Check(L_ADD, 13, "right after open paren", "fn add(a, b)", 0)
Check(L_ADD, 14, "on first argument", "fn add(a, b)", 0)
Check(L_ADD, 15, "on second argument", "fn add(a, b)", 1)
Check(L_ADD, 20, "on closing paren", "fn add(a, b)", 1)
Check(L_ADD, 21, "past the closing paren", void, 0)
r = SigAt(L_ADD, 13)
sigs = r.get("signatures")
params = sigs[0].get("parameters")
assert(params.len == 2, "add declares two parameters")
assert(params[0].get("label")[0] == 7 && params[0].get("label")[1] == 8, "param a offsets")
assert(params[1].get("label")[0] == 10 && params[1].get("label")[1] == 11, "param b offsets")

# Multi-line call: the comma count spans rows.
Check(L_MULTI, 4, "multi-line second argument", "fn add(a, b)", 1)

# Nested calls: the innermost unclosed paren wins, commas count at its
# depth only.
Check(L_NESTED, 15, "outer callee before inner call", "fn outer(x)", 0)
Check(L_NESTED, 19, "inner first argument", "fn add(a, b)", 0)
Check(L_NESTED, 22, "inner second argument", "fn add(a, b)", 1)

# Graph declaration signature.
Check(L_GRAPH, 9, "graph declaration", "graph flow(n)", 0)

# Builtin method through the stub manifest (name-only knowledge).
Check(L_METHOD, 12, "builtin method", "method upper()", 0)

# Native module function through the stub manifest (argNames).
r = SigAt(L_STUB, 15)
assert(r != void, "stub answers the module function")
label = r.get("signatures")[0].get("label")
assert(label.startsWith("fn parse("), "module fn label shape, got: " + label)
assert(r.get("signatures")[0].get("parameters").len >= 1, "module fn has parameters")
assert(r.get("activeParameter") == 0, "module fn active parameter")

# Not inside a call / unknown callee -> null.
Check(3, 4, "statement body is not a call", void, 0)
Check(L_UNKNOWN, 11, "unknown callee", void, 0)
Check(5, 0, "blank line", void, 0)

c.notify("exit", {})
c.p.wait()

try {
    fs.removeTree(WS)
    fs.removeTree(stubDir)
} catch e {
}

<: "PASS: lsp signatureHelp"
