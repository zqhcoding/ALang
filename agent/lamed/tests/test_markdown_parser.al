import ../agent/tui/markdown as md

# Test block parsing
tokens = md.ParseMarkdown("# Hello\n- item1\n> quote\n```py\nprint(42)\n```", true)
<: "Block tokens: " + tokens.len + "\n"
for t : tokens {
    <: t["type"] + "\n"
}

# Test inline parsing
segments = md.ParseInline("This is **bold** and *italic* text with `code` inside")
<: "Inline segments: " + segments.len + "\n"
for seg : segments {
    <: "  [" + seg["text"] + "] style=" + seg["style"].keys().toString() + "\n"
}

# Test heading style
hs2 = md.HeadingStyle(2)
<: "H2 style keys: " + hs2.keys().toString() + "\n"

# Test measure height
h = md.MeasureMarkdownHeight("# Title\nParagraph\n- list\n```py\nx=1\n```", 80, true)
<: "Height: " + h + "\n"
