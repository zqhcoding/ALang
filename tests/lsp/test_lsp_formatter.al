#!al
# LSP formatter consistency: whole-document formatting applies the design rules
# (4-space indent, brace on the header line, spaced binary operators,
# comma spacing, compact slice colons), comments and blank lines survive,
# and formatting is IDEMPOTENT (format(format(x)) == format(x)).

import json
import lsp_client

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})

# Deliberately messy input: no indent on the body, tight and loose spacing
# mixed, a trailing comment, a blank line, and a slice colon.
src = "function add(a,b) {\n" +
      "s = \"hello\"\n" +
      "t = s[1:3]\n" +
      "\n" +
      "return a+b # trailing note\n" +
      "}\n"
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_lsp_format_fixture.al")
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al", "version": 1, "text": src}})
c.waitNotification("textDocument/publishDiagnostics", 5000)

id2 = c.req("textDocument/formatting", {"textDocument": {"uri": uri}, "options": {}})
resp = c.waitResponse(id2, 5000)
edits = resp.get("result")
assert(edits.len == 1, "whole-document formatting returns one edit")
formatted = edits[0].get("newText")

# Body statements are indented 4 spaces.
assert(formatted.contains("\n    s = \"hello\""), "body indented: " + json.dumps(formatted))
# Comma gets its space.
assert(formatted.contains("add(a, b)"), "comma spacing applied")
# Binary operator gets spaces.
assert(formatted.contains("a + b"), "binary operator spacing applied")
# Slice colon stays compact.
assert(formatted.contains("s[1:3]"), "slice colon stays compact")
# The trailing comment survives.
assert(formatted.contains("# trailing note"), "trailing comment preserved")
# The blank line inside the body survives.
assert(formatted.contains("\n\n"), "blank line preserved")
# Idempotency: formatting the formatted text again is a no-op edit set.
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 2},
          "contentChanges": [{"text": formatted}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
id3 = c.req("textDocument/formatting", {"textDocument": {"uri": uri}, "options": {}})
resp3 = c.waitResponse(id3, 5000)
edits3 = resp3.get("result")
assert(edits3.len == 1, "second formatting returns one edit")
assert(edits3[0].get("newText") == formatted, "formatting is idempotent")

# Range formatting: reformat only the slice line (line 2, 0-based).
c.notify("textDocument/didChange",
         {"textDocument": {"uri": uri, "version": 3},
          "contentChanges": [{"text": "x = 1\ny = s[  1:3 ]\n"}]})
c.waitNotification("textDocument/publishDiagnostics", 5000)
id4 = c.req("textDocument/rangeFormatting",
            {"textDocument": {"uri": uri},
             "range": {"start": {"line": 1, "character": 0}, "end": {"line": 1, "character": 12}},
             "options": {}})
resp4 = c.waitResponse(id4, 5000)
edits4 = resp4.get("result")
assert(edits4.len == 1, "range formatting returns one edit")
assert(edits4[0].get("newText") == "y = s[1:3]\n", "range formatting normalizes the slice line: " +
       json.dumps(edits4[0].get("newText")))

c.notify("exit", {})
c.p.wait()

<: "PASS: lsp formatter"
