#!al
# LSP documentSymbol + workspace/symbol consistency: hierarchical symbols
# (functions/classes/members/consts) and workspace-wide lookup.

import fs
import lsp_client
import os

# The workspace fixture: two files under one root so the workspace index
# walk covers them; only the first is didOpen'd by the client.
WS = lsp_client.tmpBase + "/als_lsp_ws_" + str(os.pid())
try {
    fs.removeTree(WS)
} catch e {
}
fs.mkDir(WS, true, false)
FIXTURE_TEXT = "# a doc comment\n" +
    "const kMax = 10\n" +
    "function add(a, b) {\n" +
    "    return a + b\n" +
    "}\n" +
    "class Greeter {\n" +
    "    prefix = \"hi\"\n" +
    "    function greet(name) {\n" +
    "        return this.prefix + \" \" + name\n" +
    "    }\n" +
    "}\n" +
    "graph net(x, y) {\n" +
    "    return x\n" +
    "}\n"
EXTRA_TEXT = "function ExtraOnlyHelper() {\n    return 1\n}\n"
fs.writeFile(WS + "/fixture.al", FIXTURE_TEXT)
fs.writeFile(WS + "/extra.al", EXTRA_TEXT)

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}, "rootUri": lsp_client.fileUri(WS)})
c.waitResponse(id, 5000)
c.notify("initialized", {})

src = FIXTURE_TEXT
uri = lsp_client.fileUri(WS) + "/fixture.al"
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

id2 = c.req("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
resp = c.waitResponse(id2, 5000)
syms = resp.get("result")
names = []
for s : syms {
    names.append(s.get("name"))
}
assert(names.contains("kMax"), "module const symbol present")
assert(names.contains("add"), "function symbol present")
assert(names.contains("Greeter"), "class symbol present")
assert(names.contains("net"), "graph symbol present")

# The class nests its members.
greeter = void
for s : syms {
    if s.get("name") == "Greeter" {
        greeter = s
    }
}
assert(greeter != void, "Greeter symbol found")
children = greeter.get("children")
assert(children != void, "class symbol has children")
childNames = []
for ch : children {
    childNames.append(ch.get("name"))
}
assert(childNames.contains("prefix"), "class attribute symbol present")
assert(childNames.contains("greet"), "class method symbol present")

# kMax is a constant (kind 14), add is a function (kind 12), Greeter a class
# (kind 5).
for s : syms {
    if s.get("name") == "kMax" {
        assert(s.get("kind") == 14, "const kind")
    }
    if s.get("name") == "add" {
        assert(s.get("kind") == 12, "function kind")
    }
    if s.get("name") == "Greeter" {
        assert(s.get("kind") == 5, "class kind")
    }
}

# Selection ranges: position inside the `add` name (line 2 0-based,
# character 10) resolves to a chain whose innermost range is that name.
id3 = c.req("textDocument/selectionRange",
            {"textDocument": {"uri": uri}, "positions": [{"line": 2, "character": 10}]})
resp3 = c.waitResponse(id3, 5000)
chains = resp3.get("result")
assert(chains.len == 1, "one chain per requested position")
inner = chains[0].get("range")
assert(inner.get("start").get("line") == 2, "innermost range is on the requested line")
assert(inner.get("start").get("character") == 9, "innermost range starts at the add name")

# workspace/symbol finds open-document symbols.
id4 = c.req("workspace/symbol", {"query": "Greet"})
resp4 = c.waitResponse(id4, 5000)
hits = resp4.get("result")
assert(hits.len >= 1, "workspace/symbol finds Greeter")
foundUri = hits[0].get("location").get("uri")
assert(foundUri == uri, "workspace/symbol hit carries the document uri")

# The open document is also a workspace file: no duplicate entries.
greeterHits = 0
for h : hits {
    if h.get("name") == "Greeter" {
        greeterHits += 1
    }
}
assert(greeterHits == 1, "open document symbols are not duplicated")

# A symbol of a file that was never opened is found through the
# workspace index, with its exact location.
id5 = c.req("workspace/symbol", {"query": "ExtraOnlyHelper"})
resp5 = c.waitResponse(id5, 5000)
fileHits = resp5.get("result")
assert(fileHits.len == 1, "workspace index finds the unopened file symbol")
extraUri = lsp_client.fileUri(WS) + "/extra.al"
assert(fileHits[0].get("location").get("uri") == extraUri,
    "the unopened file symbol anchors to its file")
start = fileHits[0].get("location").get("range").get("start")
assert(start.get("line") == 0, "the symbol location is on its line")
assert(start.get("character") == 9, "the symbol location starts at the name")

c.notify("exit", {})
c.p.wait()

try {
    fs.removeTree(WS)
} catch e {
}

<: "PASS: lsp symbols"
