import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout
import ../agent/tui/render
import ../agent/tui/markdown as md
import ../agent/tui/code_tokenizer as ct

# Integration test: verify all 16 widget factories produce valid dicts
widgetTypes = []

w1 = widget.App({}, [])
assert(w1["type"] == "App", "App type check")
widgetTypes.append(w1["type"])

w2 = widget.Box({"border": true, "title": "Test"}, [])
assert(w2["type"] == "Box", "Box type check")
widgetTypes.append(w2["type"])

w3 = widget.Text("Hello", {})
assert(w3["type"] == "Text", "Text type check")
widgetTypes.append(w3["type"])

w4 = widget.Input(0, "> ", {})
assert(w4["type"] == "Input", "Input type check")
widgetTypes.append(w4["type"])

w5 = widget.HLine({})
assert(w5["type"] == "HLine", "HLine type check")
widgetTypes.append(w5["type"])

w6 = widget.Spinner(void, 80, false)
assert(w6["type"] == "Spinner", "Spinner type check")
widgetTypes.append(w6["type"])

w7 = widget.ScrollView({}, [])
assert(w7["type"] == "ScrollView", "ScrollView type check")
widgetTypes.append(w7["type"])

w8 = widget.List({"items": ["a", "b"], "selectedIndex": 0})
assert(w8["type"] == "List", "List type check")
widgetTypes.append(w8["type"])

w9 = widget.Progress(0.5, 20, {})
assert(w9["type"] == "Progress", "Progress type check")
widgetTypes.append(w9["type"])

w10 = widget.TextNode([{"text": "x", "style": {"bold": true}}], {})
assert(w10["type"] == "TextNode", "TextNode type check")
widgetTypes.append(w10["type"])

w11 = widget.ScrollBar({"viewportSize": 10, "totalSize": 50}, {})
assert(w11["type"] == "ScrollBar", "ScrollBar type check")
widgetTypes.append(w11["type"])

w12 = widget.ScrollBox({"height": 10}, [widget.Text("a", {})])
assert(w12["type"] == "ScrollBox", "ScrollBox type check")
widgetTypes.append(w12["type"])

w13 = widget.Markdown("# Title", {"conceal": true}, {})
assert(w13["type"] == "Markdown", "Markdown type check")
widgetTypes.append(w13["type"])

w14 = widget.Code("x = 1", "python", {"lineNumbers": true}, {})
assert(w14["type"] == "Code", "Code type check")
widgetTypes.append(w14["type"])

w15 = widget.TextTable({"headers": ["A", "B"], "rows": [["1", "2"]]}, {})
assert(w15["type"] == "TextTable", "TextTable type check")
widgetTypes.append(w15["type"])

w16 = widget.Textarea({"lines": ["text"], "height": 5}, {})
assert(w16["type"] == "Textarea", "Textarea type check")
widgetTypes.append(w16["type"])

<: "All " + widgetTypes.len + " widget types verified\n"

# Verify markdown parser integration
mdTokens = md.ParseMarkdown("# Hello\n- item\n> quote", true)
assert(mdTokens.len == 3, "should have 3 markdown tokens")

# Verify code tokenizer integration
pyTokens = ct.TokenizeLine("def foo():", "python")
assert(pyTokens.len > 0, "should have Python tokens")
assert(pyTokens[0]["tokenType"] == "keyword", "def should be keyword")

# Verify style merge
base = {"fg": ansi.RGB(255, 255, 255), "dim": true}
override = {"bold": true}
merged = style.MergeStyles(base, override)
assert(merged.get("bold", false) == true, "merged should have bold")
assert(merged.get("dim", false) == true, "merged should preserve dim")

# Verify layout assigns positions
allW = widget.App({}, [
    widget.Box({"border": true, "height": 5}, [widget.Text("test", {})]),
    widget.HLine({}),
    widget.Text("Footer", {})
])
layout.LayoutRoot(allW, 40, 10)
assert(allW["_width"] == 40, "root width should be 40")

# Verify ComputeColWidths and PadCell utility functions
colWidths = render.ComputeColWidths(["A", "B"], [["1", "22"]])
assert(colWidths[0] == 1, "col 0 width should be 1")
assert(colWidths[1] == 2, "col 1 width should be 2")

cell = render.PadCell("Hi", 6, "left")
assert(cell == "Hi    ", "left pad should be correct")

<: "Integration test complete — all widgets, parsers, and utilities verified\n"
