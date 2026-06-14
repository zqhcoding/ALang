import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout
import ../agent/tui/markdown as md
import ../agent/tui/code_tokenizer as ct

# Test 1: Markdown factory — verify all props
mk1 = widget.Markdown("", {}, {})
<: "Test 1: Markdown type: " + mk1["type"] + "\n"
<: "  content: " + mk1["props"]["content"] + "\n"
<: "  conceal: " + mk1["props"]["conceal"] + "\n"
<: "  width: " + mk1["props"]["width"] + "\n"
<: "  children.len: " + mk1["children"].len + "\n"

# Test 2: Markdown factory with content
mk2 = widget.Markdown("# Hello World\n- item1\n> quote", {"conceal": true}, {"fg": ansi.RGB(255, 255, 255)})
<: "Test 2: content: " + mk2["props"]["content"].len + "\n"
<: "  conceal: " + mk2["props"]["conceal"] + "\n"
assert(mk2["props"]["content"].len > 0, "content should be non-empty")

# Test 3: Markdown layout
layout.LayoutVertical(mk2, 1, 1, 40, 10)
<: "Test 3: _x: " + mk2["_x"] + "\n"
<: "  _y: " + mk2["_y"] + "\n"
<: "  _width: " + mk2["_width"] + "\n"
<: "  _height: " + mk2["_height"] + "\n"
assert(mk2["_x"] == 1, "x should be 1")
assert(mk2["_width"] == 40, "width should be 40")

# Test 4: Markdown parser integration — heading
tokens4 = md.ParseMarkdown("# Title", true)
assert(tokens4.len == 1, "should have 1 token")
assert(tokens4[0]["type"] == "heading", "token should be heading")
assert(tokens4[0]["level"] == 1, "heading level should be 1")
assert(tokens4[0]["content"] == "Title", "heading content should be Title")

# Test 5: Markdown parser — paragraph with inline styles
tokens5 = md.ParseMarkdown("This has **bold** and *italic* text", true)
assert(tokens5.len == 1, "should have 1 paragraph token")
segments5 = md.ParseInline(tokens5[0]["content"])
assert(segments5.len >= 5, "should have at least 5 inline segments")
# Verify bold segment exists
foundBold = false
for seg : segments5 {
    if seg.get("style", {}).get("bold", false) == true { foundBold = true }
}
assert(foundBold, "should find a bold segment")

# Test 6: Markdown parser — code block
tokens6 = md.ParseMarkdown("```python\nprint(42)\n```", true)
assert(tokens6.len == 1, "should have 1 code_block token")
assert(tokens6[0]["type"] == "code_block", "should be code_block")
assert(tokens6[0]["lang"] == "python", "lang should be python")

# Test 7: Markdown parser — blockquote
tokens7 = md.ParseMarkdown("> This is a quote", true)
assert(tokens7.len == 1, "should have 1 blockquote token")
assert(tokens7[0]["type"] == "blockquote", "should be blockquote")
assert(tokens7[0]["content"] == "This is a quote", "quote content should match")

# Test 8: Markdown parser — unordered list
tokens8 = md.ParseMarkdown("- list item", true)
assert(tokens8.len == 1, "should have 1 unordered_list token")
assert(tokens8[0]["type"] == "unordered_list", "should be unordered_list")

# Test 9: Markdown parser — ordered list
tokens9 = md.ParseMarkdown("1. first item", true)
assert(tokens9.len == 1, "should have 1 ordered_list token")
assert(tokens9[0]["type"] == "ordered_list", "should be ordered_list")
assert(tokens9[0]["number"] == "1", "number should be 1")

# Test 10: Markdown parser — horizontal rule
tokens10 = md.ParseMarkdown("---", true)
assert(tokens10.len == 1, "should have 1 hr token")
assert(tokens10[0]["type"] == "hr", "should be hr")

# Test 11: Markdown parser — inline code
segments11 = md.ParseInline("Run `print()` now")
foundCode = false
for seg : segments11 {
    if seg.get("style", {}).get("fg", "").len > 0 { foundCode = true }
}
assert(foundCode, "should find an inline code segment with fg color")

# Test 12: Markdown parser — link
segments12 = md.ParseInline("Click [here](http://example.com)")
foundLink = false
for seg : segments12 {
    if seg.get("style", {}).get("underline", false) == true { foundLink = true }
}
assert(foundLink, "should find a link segment with underline")

# Test 13: HeadingStyle for each level
for level : [1, 2, 3, 4, 5, 6] {
    hs = md.HeadingStyle(level)
    assert(hs.get("bold", false) == true || hs.get("dim", false) == true, "heading style should have bold or dim")
}

# Test 14: MeasureMarkdownHeight
mdContent = "# Title\nParagraph\n- item\n```py\nx=1\n```"
h14 = md.MeasureMarkdownHeight(mdContent, 40, true)
assert(h14 > 0, "height should be positive")
<: "Test 14: measured height: " + h14 + "\n"

# Test 15: Conceal mode — verify syntax markers stripped
tokens15 = md.ParseMarkdown("# Heading", true)
assert(tokens15[0]["content"] == "Heading", "conceal mode should strip # prefix")
tokens15b = md.ParseMarkdown("# Heading", false)
# In non-conceal mode, raw field preserves the full line
assert(tokens15b[0]["raw"] == "# Heading", "non-conceal raw should have # prefix")

<: "All Markdown widget tests passed\n"
