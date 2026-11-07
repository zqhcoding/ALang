# Byte-correct LSP framing probe: multibyte payload through the als server
import json
import lsp_client

c = lsp_client.LspClient()
alsPath = c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

uri = "file:///tmp/als_lsp_cjk.al"
text = "s = \"中文中文\"\nt = 1\n"
# hand-built frame with BYTE length (the shared helper uses .len = chars)
body = json.dumps({"jsonrpc": "2.0", "method": "textDocument/didOpen",
    "params": {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": text}}})
c.p.write("Content-Length: " + str(body.byteLen) + "\r\n\r\n" + body)
diag = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(diag != void, "CJK didOpen got diagnostics (byte-correct framing)")

# incremental splice at a byte column inside the CJK run
ins = {"jsonrpc": "2.0", "method": "textDocument/didChange",
    "params": {"textDocument": {"uri": uri, "version": 2},
        "contentChanges": [{"range": {"start": {"line": 0, "character": 19}, "end": {"line": 0, "character": 19}}, "text": "X"}]}}
body2 = json.dumps(ins)
c.p.write("Content-Length: " + str(body2.byteLen) + "\r\n\r\n" + body2)
d2 = c.waitNotification("textDocument/publishDiagnostics", 5000)
assert(d2 != void, "CJK incremental change accepted")
sid = c.req("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
r = c.waitResponse(sid, 5000)
assert(r.get("result") != void, "documentSymbol after CJK edits")
print("PASS lsp cjk byte framing probe")
c.exit()
