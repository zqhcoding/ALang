#!al
# LSP inlayHint consistency: the analysis pass records the inferred
# initializer type of every unannotated name-target assignment (the
# compiler's own inference -- annotated declarations are skipped) and the
# hints attach in the gap right after the target name. Broken parses
# yield no hints.

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

FIXTURE_TEXT = "x = 3\n" +
    "y = 4.5\n" +
    "s = \"a\" + \"b\"\n" +
    "big = [1, 2]\n" +
    "n : int = 7\n" +
    "function f(p) {\n" +
    "    local = p\n" +
    "    pair, rest = [1, \"x\"]\n" +
    "}\n"
WS = lsp_client.tmpBase + "/als_inlay_ws_" + str(os.pid())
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

uri = lsp_client.fileUri(WS) + "/fixture.al"
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": FIXTURE_TEXT}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

rid = c.req("textDocument/inlayHint", {"textDocument": {"uri": uri},
    "range": {"start": {"line": 0, "character": 0}, "end": {"line": 99, "character": 0}}})
resp = c.waitResponse(rid, 5000)
hints = resp.get("result")

# (line0, character, label) of every expected hint, in wire order
WANT = [
    [0, 1, ": int"],
    [1, 1, ": float"],
    [2, 1, ": str"],
    [3, 3, ": list[int, int]"],
    [7, 8, ": int"],
    [7, 14, ": str"]
]
assert(hints != void, "inlayHint returns a list")
assert(hints.len == WANT.len, "hint count, got: " + str(hints.len))
i = 0
while i < WANT.len {
    h = hints[i]
    ln = h.get("position").get("line")
    ch = h.get("position").get("character")
    lb = h.get("label")
    assert(ln == WANT[i][0], "hint " + str(i) + " line, got: " + str(ln))
    assert(ch == WANT[i][1], "hint " + str(i) + " character, got: " + str(ch))
    assert(lb == WANT[i][2], "hint " + str(i) + " label, got: " + lb)
    assert(h.get("kind") == 1, "hint kind is Type")
    i += 1
}

# a broken parse degrades to no hints (the analysis pass needs a clean AST)
broken = "x = 3\nfn broken( {\n"
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
    "contentChanges": [{"text": broken}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
rid = c.req("textDocument/inlayHint", {"textDocument": {"uri": uri},
    "range": {"start": {"line": 0, "character": 0}, "end": {"line": 9, "character": 0}}})
resp = c.waitResponse(rid, 5000)
hints = resp.get("result")
assert(hints != void && hints.len == 0, "broken parse yields no hints")

c.notify("exit", {})
c.p.wait()

try {
    fs.removeTree(WS)
} catch e {
}

<: "PASS: lsp inlayHint"
