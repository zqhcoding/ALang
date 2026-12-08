#!al
# LSP diagnostics consistency: didOpen publishes parse diagnostics (multiple
# errors with recovery), didChange republishes (empty when fixed),
# didClose clears.

import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

# Broken source: two independent statement errors on different lines.
src = "a = 1\nx = )\nb = 2\ny = }\nc = 3\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_diag_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
note = c.waitNotification("textDocument/publishDiagnostics", 5000)
params = note.get("params")
assert(params.get("uri") == uri, "diagnostics carry the document uri")
diags = params.get("diagnostics")
assert(diags.len == 2, "two statement errors reported, got " + str(diags.len))
assert(diags[0].get("severity") == 1, "parse errors are severity 1")
assert(diags[0].get("source") == "als", "diagnostics carry the als source tag")
assert(diags[0].get("range") != void, "diagnostics carry a range")
# The clean statements' lines must not be reported as errors.
firstLine = diags[0].get("range").get("start").get("line")
secondLine = diags[1].get("range").get("start").get("line")
assert(firstLine != secondLine, "the two errors are anchored at different lines")

# Fix the file: full sync republishes with zero diagnostics.
fixed = "x = 1 + 2\ny = 2\nz = (3)\nw = 4\n"
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 2},
          "contentChanges": [{"text": fixed}]})
note2 = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(note2.get("params").get("diagnostics").len == 0, "fixed file has no diagnostics")

# didClose clears the published set.
c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
note3 = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(note3.get("params").get("uri") == uri, "didClose republishes for the closed uri")
assert(note3.get("params").get("diagnostics").len == 0, "didClose clears diagnostics")

c.notify("exit", {})
c.p.wait()

<: "PASS: lsp diagnostics"
