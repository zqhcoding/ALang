#!al
# LSP lifecycle consistency: initialize -> capabilities + serverInfo,
# unknown method -> MethodNotFound, shutdown -> null, exit -> code 0.

import lsp_client

c = lsp_client.LspClient()
c.init()

# initialize
id = c.req("initialize", {"capabilities": {"general": {"positionEncodings": ["utf-8", "utf-16"]}}})
resp = c.waitResponse(id, 5000)
caps = resp.get("result").get("capabilities")
assert(caps != void, "initialize returns capabilities")
assert(caps.get("positionEncoding") == "utf-8", "utf-8 preferred when offered")
assert(caps.get("textDocumentSync").get("change") == 2, "incremental text sync advertised")
assert(caps.get("documentSymbolProvider") == true, "documentSymbol advertised")
assert(caps.get("foldingRangeProvider") == true, "foldingRange advertised")
assert(caps.get("selectionRangeProvider") == true, "selectionRange advertised")
assert(caps.get("semanticTokensProvider") != void, "semanticTokens advertised")
assert(caps.get("documentFormattingProvider") == true, "formatting advertised")
assert(caps.get("workspaceSymbolProvider") == true, "workspaceSymbol advertised")
info = resp.get("result").get("serverInfo")
assert(info.get("name") == "als", "serverInfo.name is als")

c.notify("initialized", {})

# unknown request -> MethodNotFound (-32601)
id2 = c.req("textDocument/noSuchFeature", {})
resp2 = c.waitResponse(id2, 5000)
assert(resp2.get("error") != void, "unknown method yields an error")
assert(resp2.get("error").get("code") == -32601, "MethodNotFound code")

# shutdown -> result null
id3 = c.req("shutdown", {})
resp3 = c.waitResponse(id3, 5000)
assert(resp3.get("result") == void, "shutdown result is null")

# exit after shutdown -> clean exit code 0
code = c.exit()
assert(code == 0, "exit after shutdown returns 0, got " + str(code))

# exit WITHOUT shutdown -> dirty exit code 1
c2 = lsp_client.LspClient()
c2.init()
id4 = c2.req("initialize", {})
c2.waitResponse(id4, 5000)
c2.notify("exit", {})
code2 = c2.p.wait()
assert(code2 == 1, "exit without shutdown returns 1, got " + str(code2))

<: "PASS: lsp lifecycle"
