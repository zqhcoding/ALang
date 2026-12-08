#!al
# textDocument/semanticTokens/full: analysis-pass classification. Type
# annotations, definition names and call callees carry the "type" (5) and
# "function" (6) legend entries on top of the lexical pass; a "void" return
# annotation is classified as a type (the lexical keyword emit at the same
# start yields), and no two tokens on a line overlap.

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
resp = c.waitResponse(id, 5000)
legend = resp.get("result").get("capabilities").get("semanticTokensProvider").get("legend").get("tokenTypes")
assert(legend.len == 7, "legend carries 7 entries, got " + str(legend.len))
assert(legend[5] == "type" && legend[6] == "function", "appended entries are type+function, got " + json.dumps(legend))
c.notify("initialized", {})

src = "function add(a, b): int {\n" +
      "    total: int = a + b\n" +
      "    items: list[str] = [\"x\"]\n" +
      "    return add(total, len(items))\n" +
      "}\n" +
      "class Pair {\n" +
      "    function mk(x) {\n" +
      "        return x\n" +
      "    }\n" +
      "}\n" +
      "p = Pair.mk(1)\n" +
      "function noop(): void {\n" +
      "    pass\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_semantic_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

id2 = c.req("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})
resp2 = c.waitResponse(id2, 5000)
data = resp2.get("result").get("data")
assert(data.len > 0 && data.len % 5 == 0, "token tuples are 5-wide, got " + str(data.len))

# Decode deltas into absolute [line, col, len, type] tokens (0-based).
tokens = []
line = 0
col = 0
for i : range(0, int(data.len / 5)) {
    dl = data[i * 5]
    dc = data[i * 5 + 1]
    if dl > 0 {
        line += dl
        col = dc
    } else {
        col += dc
    }
    tokens.append([line, col, data[i * 5 + 2], data[i * 5 + 3]])
}

function kindAt(ln, cn) {
    for t : tokens {
        if t[0] == ln && t[1] == cn {
            return t[3]
        }
    }
    return -1
}

# Definitions: function name -> function, class name -> type.
assert(kindAt(0, 9) == 6, "function definition name is 'function'")
assert(kindAt(5, 6) == 5, "class definition name is 'type'")
assert(kindAt(6, 13) == 6, "method definition name is 'function'")
# Annotations: base and parameterized names are types.
assert(kindAt(0, 20) == 5, "return annotation 'int' is 'type'")
assert(kindAt(1, 11) == 5, "assignment annotation 'int' is 'type'")
assert(kindAt(2, 11) == 5, "parameterized base 'list' is 'type'")
assert(kindAt(2, 16) == 5, "parameterized param 'str' is 'type'")
# Callees: bare recursion, intrinsic, and qualified method call.
assert(kindAt(3, 11) == 6, "bare call callee is 'function'")
assert(kindAt(3, 22) == 6, "intrinsic call callee is 'function'")
assert(kindAt(10, 9) == 6, "qualified method callee is 'function'")
assert(kindAt(10, 4) == -1, "namespace qualifier stays unclassified")
# Void return annotation: the type record wins over the lexical keyword.
assert(kindAt(11, 17) == 5, "'void' in a return annotation is 'type'")
for t : tokens {
    if t[0] == 11 && t[1] == 17 {
        assert(t[3] == 5, "no duplicate keyword token at the 'void' start")
    }
}
# Lexical classification still intact: 'function' keyword, string, number.
assert(kindAt(0, 0) == 0, "'function' keyword is a keyword")
assert(kindAt(2, 24) == 3, "string literal is a string")
assert(kindAt(10, 12) == 4, "number literal is a number")
# No overlapping tokens on one line.
for i : range(0, tokens.len) {
    for j : range(0, tokens.len) {
        if i == j || tokens[i][0] != tokens[j][0] {
            continue
        }
        a = tokens[i]
        b = tokens[j]
        if a[1] < b[1] && a[1] + a[2] > b[1] {
            assert(false, "tokens overlap: " + json.dumps(a) + " vs " + json.dumps(b))
        }
    }
}

c.exit()
print("PASS: lsp semantic tokens (analysis classification)")
