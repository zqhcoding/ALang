import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget

# Test TextNode factory
segments = [
    {"text": "Hello ", "style": {}},
    {"text": "bold", "style": {"bold": true}},
    {"text": " and ", "style": {}},
    {"text": "colored", "style": {"fg": ansi.RGB(86, 156, 214)}}
]
tn = widget.TextNode(segments, {"dim": true})
<: "TextNode type: " + tn["type"] + "\n"
<: "TextNode segments: " + tn["props"]["segments"].len + "\n"
<: "TextNode style keys: " + tn["style"].keys().toString() + "\n"

# Test MergeStyles
base = {"fg": ansi.RGB(255, 255, 255), "dim": true}
override = {"bold": true, "fg": ansi.RGB(86, 156, 214)}
merged = style.MergeStyles(base, override)
<: "Merged keys: " + merged.keys().toString() + "\n"
boldVal = merged.get("bold", false)
if boldVal == true {
    <: "Merged bold: true\n"
} else {
    <: "Merged bold: false\n"
}
