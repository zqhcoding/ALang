#!al
# LSP codeAction consistency: a cursor on an unannotated variable target
# (the analysis pass records the compiler-inferred type, the same engine as
# inlayHint) offers exactly one refactor action whose WorkspaceEdit inserts
# ": <type>" right after the name. Annotated targets and positions off any
# target yield no actions.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
resp = c.waitResponse(id, 5000)
caps = resp.get("result").get("capabilities")
assert(caps.get("codeActionProvider") == true, "codeActionProvider advertised")
c.notify("initialized", {})

src = "total = 42\n" +
      "n : int = 7\n" +
      "pair, rest = [1, \"x\"]\n" +
      "function f(p) {\n" +
      "    local = 12\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_codeaction_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

function CodeActionAt(ln, ch) {
    rid = c.req("textDocument/codeAction", {"textDocument": {"uri": uri},
        "range": {"start": {"line": ln, "character": ch}, "end": {"line": ln, "character": ch}},
        "context": {"diagnostics": []}})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

# cursor on 'total' (row 0): one annotate action
acts = CodeActionAt(0, 2)
assert(acts.len == 1, "one action on the target, got " + str(acts.len))
a = acts[0]
assert(a.get("kind") == "refactor", "kind is refactor, got " + str(a.get("kind")))
assert(a.get("title") == "Annotate 'total' as 'int'", "title, got " + str(a.get("title")))
edit = a.get("edit").get("changes").get(uri)
assert(edit != void && edit.len == 1, "one edit under the document uri")
e = edit[0]
assert(e.get("newText") == ": int", "edit inserts ': int', got " + str(e.get("newText")))
rg = e.get("range")
assert(rg.get("start").get("line") == 0 && rg.get("start").get("character") == 5,
    "insert right after the name, got " + json.dumps(rg.get("start")))
assert(rg.get("end").get("line") == 0 && rg.get("end").get("character") == 5, "zero-width edit")
assert(a.get("diagnostics").len == 0, "no diagnostics attached")

# cursor inside the annotated declaration (row 1): no action
acts = CodeActionAt(1, 2)
assert(acts.len == 0, "annotated target yields no action, got " + str(acts.len))

# multi-assign targets: each name carries its own inferred type
acts = CodeActionAt(2, 1)
assert(acts.len == 1, "multi-assign first target, got " + str(acts.len))
assert(acts[0].get("title") == "Annotate 'pair' as 'int'", "pair action, got " + str(acts[0].get("title")))
acts = CodeActionAt(2, 7)
assert(acts.len == 1, "multi-assign second target, got " + str(acts.len))
assert(acts[0].get("title") == "Annotate 'rest' as 'str'", "rest action, got " + str(acts[0].get("title")))

# cursor inside a function body on the unannotated local (row 4)
acts = CodeActionAt(4, 6)
assert(acts.len == 1, "local target inside a function, got " + str(acts.len))
assert(acts[0].get("edit").get("changes").get(uri)[0].get("newText") == ": int",
    "local edit inserts ': int'")

# position off any target (whitespace row 3): no actions
acts = CodeActionAt(3, 0)
assert(acts.len == 0, "empty position yields no action, got " + str(acts.len))

# broken parse degrades to no actions
c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
    "contentChanges": [{"text": "x = 3\nfn broken( {\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
acts = CodeActionAt(0, 0)
assert(acts.len == 0, "broken parse yields no action, got " + str(acts.len))

c.exit()
print("PASS: lsp codeAction (annotate with inferred type)")
