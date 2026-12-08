#!al
# Incremental text sync (TextDocumentSyncKind 2): didChange
# contentChanges with ranges splice the server text in order (insert,
# replace, delete, multi-change batches), a range-less change still
# replaces the whole document, and the analyzed views (documentSymbol,
# inlayHint) reflect the patched text.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
resp = c.waitResponse(id, 5000)
sync = resp.get("result").get("capabilities").get("textDocumentSync")
assert(sync.get("change") == 2, "incremental sync advertised, got " + str(sync))
c.notify("initialized", {})

uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_incr_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1,
    "text": "x = 1\ny = \"s\"\nfunction alpha() {\n    return x\n}\n"}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

function Symbols() {
    sid = c.req("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
    r = c.waitResponse(sid, 5000)
    out = []
    for s : r.get("result") {
        out.append(s.get("name"))
    }
    return out
}

function Inlays() {
    sid = c.req("textDocument/inlayHint", {"textDocument": {"uri": uri},
        "range": {"start": {"line": 0, "character": 0}, "end": {"line": 9, "character": 0}}})
    r = c.waitResponse(sid, 5000)
    out = []
    for h : r.get("result") {
        out.append(h.get("label"))
    }
    return out
}

# ranged insert: a new function spliced at the document end (the empty
# trailing line after the closing brace)
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
    "contentChanges": [{"range": {"start": {"line": 5, "character": 0},
        "end": {"line": 5, "character": 0}},
        "text": "function gamma() {\n    return y\n}\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
syms = Symbols()
assert(syms.contains("alpha") && syms.contains("gamma"),
    "inserted function is analyzed, got " + json.dumps(syms))

# ranged replace: 1 -> 3.5 flips the inferred type of x
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 3},
    "contentChanges": [{"range": {"start": {"line": 0, "character": 4},
        "end": {"line": 0, "character": 5}}, "text": "3.5"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
labels = Inlays()
assert(labels.contains(": float"), "patched initializer re-analyzed, got " + json.dumps(labels))

# a two-change batch applies in order: delete y's line, then rename alpha
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 4},
    "contentChanges": [
        {"range": {"start": {"line": 1, "character": 0}, "end": {"line": 2, "character": 0}},
            "text": ""},
        {"range": {"start": {"line": 1, "character": 9}, "end": {"line": 1, "character": 14}},
            "text": "delta"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
syms = Symbols()
assert(!syms.contains("alpha") && syms.contains("delta"),
    "batch applied in order, got " + json.dumps(syms))
labels = Inlays()
assert(!labels.contains(": str"), "deleted line left the analysis")

# a range-less change still replaces the whole document (full sync stays legal)
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 5},
    "contentChanges": [{"text": "only = true\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
syms = Symbols()
assert(syms.len == 1 && syms[0] == "only", "full replacement reset the document, got " + json.dumps(syms))

c.exit()
print("PASS: lsp incremental sync")
