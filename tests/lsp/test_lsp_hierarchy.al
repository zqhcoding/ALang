#!al
# LSP call/type hierarchy consistency: prepare resolves the innermost
# definition at the position (preferring the name span); incoming calls map
# identifier occurrences to the innermost enclosing function (definition
# names never count as call sites); outgoing calls resolve the analysis
# pass's callee records against top-level function declarations (method and
# constructor calls stay unresolved, the documented v1 boundary); type
# hierarchy walks class bases across open and indexed files.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
resp = c.waitResponse(id, 5000)
caps = resp.get("result").get("capabilities")
assert(caps.get("callHierarchyProvider") == true, "callHierarchyProvider advertised")
assert(caps.get("typeHierarchyProvider") == true, "typeHierarchyProvider advertised")
c.notify("initialized", {})

src = "function helper() {\n" +
      "    return 1\n" +
      "}\n" +
      "function caller() {\n" +
      "    return helper()\n" +
      "}\n" +
      "class Base {\n" +
      "    function greet() {\n" +
      "        return \"hi\"\n" +
      "    }\n" +
      "}\n" +
      "class Derived(Base) {\n" +
      "    function greet() {\n" +
      "        return Base.greet(self) + \"!\"\n" +
      "    }\n" +
      "}\n" +
      "function main() {\n" +
      "    caller()\n" +
      "    d = Derived()\n" +
      "    return d.greet()\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_hierarchy_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

function PrepareAt(ln, ch) {
    rid = c.req("textDocument/prepareCallHierarchy", {"textDocument": {"uri": uri},
        "position": {"line": ln, "character": ch}})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

function PrepareTypeAt(ln, ch) {
    rid = c.req("textDocument/prepareTypeHierarchy", {"textDocument": {"uri": uri},
        "position": {"line": ln, "character": ch}})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

function Incoming(item) {
    rid = c.req("callHierarchy/incomingCalls", {"item": item})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

function Outgoing(item) {
    rid = c.req("callHierarchy/outgoingCalls", {"item": item})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

function Supertypes(item) {
    rid = c.req("typeHierarchy/supertypes", {"item": item})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

function Subtypes(item) {
    rid = c.req("typeHierarchy/subtypes", {"item": item})
    r = c.waitResponse(rid, 5000)
    return r.get("result")
}

# prepare: on the definition name resolves that function
items = PrepareAt(3, 10)
assert(items.len == 1, "prepare on 'caller' yields one item, got " + str(items.len))
callerItem = items[0]
assert(callerItem.get("name") == "caller", "item name, got " + str(callerItem.get("name")))
assert(callerItem.get("kind") == 12, "function kind, got " + str(callerItem.get("kind")))
assert(callerItem.get("uri") == uri, "item uri")
assert(callerItem.get("selectionRange").get("start").get("line") == 3, "selection line")
assert(callerItem.get("selectionRange").get("start").get("character") == 9, "selection character")
assert(callerItem.get("range").get("end").get("line") == 5, "declaration range covers the body")

# prepare inside a body falls back to the enclosing function
items = PrepareAt(4, 10)
assert(items.len == 1 && items[0].get("name") == "caller", "enclosing fallback, got " + json.dumps(items))

# incoming: helper is called from caller (line 5, 1-based)
items = PrepareAt(0, 10)
helperItem = items[0]
inc = Incoming(helperItem)
assert(inc.len == 1, "helper has one caller, got " + str(inc.len))
assert(inc[0].get("from").get("name") == "caller", "caller is the caller")
assert(inc[0].get("fromRanges")[0].get("start").get("line") == 4, "call site line, got " +
    json.dumps(inc[0].get("fromRanges")))

# incoming: caller is called from main (line 18, 1-based)
inc = Incoming(callerItem)
assert(inc.len == 1, "caller has one caller, got " + str(inc.len))
assert(inc[0].get("from").get("name") == "main", "main is the caller")
assert(inc[0].get("fromRanges")[0].get("start").get("line") == 17, "main's call site line")

# incoming on a method: Derived.greet's def line is NOT a call site; the
# explicit Base.greet(self) call and d.greet() are
items = PrepareAt(7, 13)
greetItem = items[0]
assert(greetItem.get("name") == "greet" && greetItem.get("kind") == 6, "method item")
inc = Incoming(greetItem)
assert(inc.len == 2, "greet has two callers, got " + str(inc.len))
names = []
for e : inc {
    names.append(e.get("from").get("name"))
}
assert(names.contains("main"), "main calls d.greet")
assert(names.contains("greet"), "Derived.greet calls Base.greet (method name)")

# outgoing: caller -> helper
out = Outgoing(callerItem)
assert(out.len == 1, "caller has one outgoing call, got " + str(out.len))
assert(out[0].get("to").get("name") == "helper", "outgoing target is helper")
assert(out[0].get("fromRanges")[0].get("start").get("line") == 4, "outgoing call site line")

# outgoing: main -> caller only (constructor and method calls stay
# unresolved, the documented v1 boundary)
items = PrepareAt(16, 9)
mainItem = items[0]
assert(mainItem.get("name") == "main", "main item")
out = Outgoing(mainItem)
assert(out.len == 1, "main has one resolved outgoing call, got " + str(out.len))
assert(out[0].get("to").get("name") == "caller", "main calls caller")

# type hierarchy: Derived -> Base
items = PrepareTypeAt(11, 6)
assert(items.len == 1 && items[0].get("name") == "Derived", "type prepare on Derived")
sup = Supertypes(items[0])
assert(sup.len == 1, "one supertype, got " + str(sup.len))
assert(sup[0].get("name") == "Base", "supertype is Base")
assert(sup[0].get("kind") == 5, "class kind")

items = PrepareTypeAt(6, 6)
baseItem = items[0]
assert(baseItem.get("name") == "Base", "type prepare on Base")
sub = Subtypes(baseItem)
assert(sub.len == 1, "one subtype, got " + str(sub.len))
assert(sub[0].get("name") == "Derived", "subtype is Derived")

# position off any definition: empty prepares
assert(PrepareAt(15, 0).len == 0, "blank position yields no call item")
assert(PrepareTypeAt(0, 10).len == 0, "function position yields no type item")

c.exit()
print("PASS: lsp call/type hierarchy")
