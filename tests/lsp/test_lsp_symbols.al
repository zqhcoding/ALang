#!al
# LSP documentSymbol + workspace/symbol consistency: hierarchical symbols
# (functions/classes/members/consts) and workspace-wide lookup.

import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

src = "# a doc comment\n" +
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
uri = "file:///tmp/als_lsp_symbol_fixture.al"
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

c.notify("exit", {})
c.p.wait()

<: "PASS: lsp symbols"
