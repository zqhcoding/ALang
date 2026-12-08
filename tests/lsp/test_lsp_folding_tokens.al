#!al
# LSP foldingRange + semanticTokens consistency: block folding lines and
# lexical token classification with delta encoding.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

src = "# header comment\n" +
      "function add(a, b) {\n" +
      "    s = \"hello\"\n" +
      "    n = 42\n" +
      "    return a + b\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_fold_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

# foldingRange: the function body folds lines 1..5 (0-based, inclusive).
id2 = c.req("textDocument/foldingRange", {"textDocument": {"uri": uri}})
resp = c.waitResponse(id2, 5000)
folds = resp.get("result")
assert(folds.len >= 1, "function body is foldable")
sawBody = false
for f : folds {
    if f.get("startLine") == 1 && f.get("endLine") == 5 {
        sawBody = true
    }
}
assert(sawBody, "fold covers lines 1..5, got " + json.dumps(folds))

# semanticTokens/full: keyword/comment/string/number all classified.
id3 = c.req("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})
resp3 = c.waitResponse(id3, 5000)
data = resp3.get("result").get("data")
assert(data.len > 0, "semantic tokens are produced")
assert(data.len % 5 == 0, "token tuples are 5-wide")

# Legend: 0 keyword, 1 operator, 2 comment, 3 string, 4 number, 5 type.
types = []
nTokens = int(data.len / 5)
for i : range(0, nTokens) {
    types.append(data[i * 5 + 3])
}
assert(types.contains(0), "keyword token present")
assert(types.contains(2), "comment token present")
assert(types.contains(3), "string token present")
assert(types.contains(4), "number token present")
assert(types.contains(1), "operator token present")

# First token: the line-0 comment, starting at column 0, length 16
# ("# header comment").
assert(data[0] == 0, "first token is on line 0")
assert(data[1] == 0, "first token starts at character 0")
assert(data[2] == 16, "comment token length")
assert(data[3] == 2, "comment classification")

c.notify("exit", {})
c.p.wait()

<: "PASS: lsp folding + semantic tokens"
