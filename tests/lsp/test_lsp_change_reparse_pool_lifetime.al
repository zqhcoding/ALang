#!al
# Guard: document re-parse must keep the shared AST pools coherent across
# repeated didChange cycles. The pool-lifetime contract (lang/lsp/frontend.h)
# allows at most one live ParseOutcome; a didChange used to mark the doc
# un-analyzed while keeping its old parse alive, so the next Analyze move-
# assigned a fresh parse over the live one and the old ~Parser's
# ClearStmtPool freed the entire pool -- including the just-created AST --
# which the workspace-index rebuild then walked (heap-use-after-free in
# CollectModuleSymbolRecords; on the Linux build host the server dies with
# SIGSEGV, observed as a publishDiagnostics timeout then a broken pipe).
#
# Drives two full change/re-publish cycles (the shape that fired the crash)
# and asserts the server answers every request and exits cleanly.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

src = "function add(a,b) {\n" +
      "s = \"hello\"\n" +
      "t = s[1:3]\n" +
      "\n" +
      "return a+b # trailing note\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_change_guard.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

# Change cycle 1: full re-parse over a stale live parse (crash shape).
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 2},
          "contentChanges": [{"text": "function add(a, b) {\n    return a + b\n}\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
id2 = c.req("textDocument/formatting", {"textDocument": {"uri": uri}, "options": {}})
resp = c.waitResponse(id2, 5000)
edits = resp.get("result")
assert(edits != void && edits.len == 1, "server answers formatting after first didChange")

# Change cycle 2: the second stale-parse window (fired the SIGSEGV on the
# Linux build host: no diagnostics ever published, later writes broken pipe).
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 3},
          "contentChanges": [{"text": "x = 1\ny = s[  1:3 ]\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
id3 = c.req("textDocument/rangeFormatting",
            {"textDocument": {"uri": uri},
             "range": {"start": {"line": 1, "character": 0}, "end": {"line": 1, "character": 12}},
             "options": {}})
resp3 = c.waitResponse(id3, 5000)
edits3 = resp3.get("result")
assert(edits3 != void && edits3.len == 1, "server answers rangeFormatting after second didChange")
assert(edits3[0].get("newText") == "y = s[1:3]\n",
       "range edit well-formed after pool churn: " + json.dumps(edits3[0].get("newText")))

c.notify("exit", {})
c.p.wait()
print("PASS: lsp change reparse pool lifetime")
