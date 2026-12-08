# Navigation end to end: definition/references/documentHighlight over
# two workspace files (cross-file definition, name-based occurrences).

import lsp_client
import fs
import os

c = lsp_client.LspClient()
c.init()

root = lsp_client.tmpBase + "/als_nav_" + str(os.pid())
fs.mkDir(root, true, false)
libUri = lsp_client.fileUri(root) + "/lib.al"
appUri = lsp_client.fileUri(root) + "/app.al"
libText = "function helper(a, b) {\n    return a + b\n}\n"
appText = "function run() {\n    return helper(1, 2)\n}\n"
fs.writeFile(root + "/lib.al", libText)
fs.writeFile(root + "/app.al", appText)

id = c.req("initialize", {"capabilities": {"general": {"positionEncodings": ["utf-8", "utf-16"]}},
    "rootUri": lsp_client.fileUri(root)})
c.waitResponse(id, 5000)
c.notify("initialized", {})

c.notify("textDocument/didOpen", {"textDocument": {"uri": appUri, "languageId": "al", "version": 1, "text": appText}})
c.notify("textDocument/didOpen", {"textDocument": {"uri": libUri, "languageId": "al", "version": 1, "text": libText}})
import time
time.sleep(0.3)

# definition on the "helper" usage in app.al (line 2, char 11) ->
# the declaration in lib.al line 1
id = c.req("textDocument/definition", {"textDocument": {"uri": appUri},
    "position": {"line": 1, "character": 11}})
resp = c.waitResponse(id, 5000)
locs = resp.get("result")
assert(locs != void, "definition returns locations")
<: "def locs=" + str(locs) + "\n"
assert(locs.len == 1, "one definition location")
assert(locs[0].get("uri") == libUri, "definition points at lib.al")
r = locs[0].get("range")
assert(r.get("start").get("line") == 0, "definition start line 0")

# references on the helper declaration -> the usage in app.al (+ decl)
<: "pre-refs\n"
id = c.req("textDocument/references", {"textDocument": {"uri": libUri},
    "position": {"line": 0, "character": 9}, "context": {"includeDeclaration": true}})
<: "refs-sent\n"
resp = c.waitResponse(id, 5000)
<: "refs-done\n"
refs = resp.get("result")
assert(refs != void && refs.len == 2, "references: decl + usage")
uris = []
for loc : refs {
    uris.append(loc.get("uri"))
}
assert(uris[0] == libUri && uris[1] == appUri, "reference uris cover both files")

# documentHighlight on "helper" usage -> both occurrences in the open docs
id = c.req("textDocument/documentHighlight", {"textDocument": {"uri": appUri},
    "position": {"line": 1, "character": 11}})
resp = c.waitResponse(id, 5000)
highs = resp.get("result")
assert(highs != void && highs.len == 1, "documentHighlight: the usage in app.al (the decl lives in lib.al)")

c.notify("exit", {})
c.exit()
fs.removeTree(root)
