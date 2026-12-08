# CJK payload through the als server: multibyte framing via the shared
# client helper (Content-Length counts octets - the helper now frames with
# .byteLen, so this exercises the req/notify channel directly).
import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_cjk.al")
text = "s = \"中文中文\"\nt = 1\n"
c.notify("textDocument/didOpen",
         {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": text}})
diag = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(diag != void, "CJK didOpen got diagnostics (helper framing)")

# incremental splice at a byte column inside the CJK run
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 2},
          "contentChanges": [{"range": {"start": {"line": 0, "character": 19}, "end": {"line": 0, "character": 19}},
                              "text": "X"}]})
d2 = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(d2 != void, "CJK incremental change accepted")
sid = c.req("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
r = c.waitResponse(sid, 5000)
assert(r.get("result") != void, "documentSymbol after CJK edits")
print("PASS lsp cjk byte framing probe")
c.exit()
