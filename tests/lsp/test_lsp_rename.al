# Rename end to end: prepareRename returns the word range; rename
# produces a WorkspaceEdit covering the occurrences in both files.

import lsp_client
import fs
import os
import json

c = lsp_client.LspClient()
c.init()

root = lsp_client.tmpBase + "/als_rename_" + str(os.pid())
fs.mkDir(root, true, false)
libUri = lsp_client.fileUri(root) + "/lib.al"
appUri = lsp_client.fileUri(root) + "/app.al"
fs.writeFile(root + "/lib.al", "function helper(a, b) {\n    return a + b\n}\n")
fs.writeFile(root + "/app.al", "function run() {\n    return helper(1, 2)\n}\n")

id = c.req("initialize", {"capabilities": {"general": {"positionEncodings": ["utf-8", "utf-16"]}},
    "rootUri": lsp_client.fileUri(root)})
c.waitResponse(id, 5000)
c.notify("initialized", {})
c.notify("textDocument/didOpen", {"textDocument": {"uri": appUri, "languageId": "al", "version": 1, "text": "function run() {\n    return helper(1, 2)\n}\n"}})
c.notify("textDocument/didOpen", {"textDocument": {"uri": libUri, "languageId": "al", "version": 1, "text": "function helper(a, b) {\n    return a + b\n}\n"}})

# prepareRename on the helper usage -> the word range + placeholder
<: "pre-prep\n"
id = c.req("textDocument/prepareRename", {"textDocument": {"uri": appUri},
    "position": {"line": 1, "character": 11}})
resp = c.waitResponse(id, 10000)
<: "prep-resp\n"
prep = resp.get("result")
assert(prep != void, "prepareRename returns a range")
assert(prep.get("placeholder") == "helper", "prepareRename placeholder")

# rename helper -> doThing: edits in both files
id = c.req("textDocument/rename", {"textDocument": {"uri": appUri},
    "position": {"line": 1, "character": 11}, "newName": "doThing"})
resp = c.waitResponse(id, 5000)
changes = resp.get("result").get("changes")
assert(changes != void, "rename returns changes")
libEdits = changes.get(libUri)
appEdits = changes.get(appUri)
assert(libEdits != void && libEdits.len == 1, "lib.al: the decl edit")
assert(appEdits != void && appEdits.len == 1, "app.al: the usage edit")
assert(libEdits[0].get("newText") == "doThing", "lib edit text")
assert(libEdits[0].get("range").get("start").get("character") == 9, "lib edit col")
assert(appEdits[0].get("range").get("start").get("line") == 1, "app edit line")

c.notify("exit", {})
fs.removeTree(root)
