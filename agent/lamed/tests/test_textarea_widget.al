import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout

# Test 1: Textarea factory — verify all props
ta1 = widget.Textarea({}, {})
<: "Test 1: Textarea type: " + ta1["type"] + "\n"
<: "  lines: " + ta1["props"]["lines"].len + "\n"
<: "  cursorRow: " + ta1["props"]["cursorRow"] + "\n"
<: "  cursorCol: " + ta1["props"]["cursorCol"] + "\n"
<: "  scrollY: " + ta1["props"]["scrollY"] + "\n"
<: "  placeholder: " + ta1["props"]["placeholder"] + "\n"
<: "  editable: " + ta1["props"]["editable"] + "\n"
<: "  children.len: " + ta1["children"].len + "\n"

# Test 2: Textarea factory with lines
lines2 = ["Hello World", "This is a test", "Third line"]
ta2 = widget.Textarea({"lines": lines2, "cursorRow": 1, "cursorCol": 5, "height": 10}, {})
<: "Test 2: lines len: " + ta2["props"]["lines"].len + "\n"
<: "  cursorRow: " + ta2["props"]["cursorRow"] + "\n"
<: "  cursorCol: " + ta2["props"]["cursorCol"] + "\n"
assert(ta2["props"]["lines"].len == 3, "should have 3 lines")
assert(ta2["props"]["cursorRow"] == 1, "cursorRow should be 1")

# Test 3: Textarea layout
layout.LayoutVertical(ta2, 1, 1, 40, 10)
<: "Test 3: _x: " + ta2["_x"] + "\n"
<: "  _width: " + ta2["_width"] + "\n"
<: "  _height: " + ta2["_height"] + "\n"
assert(ta2["_x"] == 1, "x should be 1")
assert(ta2["_height"] == 10, "height should be 10")

# Test 4: Textarea with placeholder
ta4 = widget.Textarea({"placeholder": "Type here...", "height": 5}, {})
assert(ta4["props"]["placeholder"] == "Type here...", "placeholder should be set")
assert(ta4["props"]["lines"].len == 0, "lines should be empty for placeholder")

# Test 5: Textarea with scrollY offset
ta5 = widget.Textarea({"lines": ["Line0", "Line1", "Line2", "Line3", "Line4"], "scrollY": 2, "height": 3}, {})
assert(ta5["props"]["scrollY"] == 2, "scrollY should be 2")

# Test 6: Textarea with editable=false
ta6 = widget.Textarea({"editable": false, "lines": ["Display only"]}, {})
assert(ta6["props"]["editable"] == false, "editable should be false")

# Test 7: Textarea with custom style
ta7 = widget.Textarea({"lines": ["Styled text"], "height": 5}, {"fg": ansi.RGB(200, 200, 200)})
assert(ta7["style"].get("fg", "").len > 0, "style should have fg")

# Test 8: Textarea with many lines
manyLines8 = []
i = 0
while i < 50 {
    manyLines8.append("Line " + i)
    i = i + 1
}
ta8 = widget.Textarea({"lines": manyLines8, "scrollY": 20, "height": 10}, {})
assert(ta8["props"]["lines"].len == 50, "should have 50 lines")
assert(ta8["props"]["scrollY"] == 20, "scrollY should be 20")

# Test 9: Textarea cursor at end of line
ta9 = widget.Textarea({"lines": ["Hello"], "cursorRow": 0, "cursorCol": 5}, {})
assert(ta9["props"]["cursorCol"] == 5, "cursorCol should be 5")

# Test 10: Textarea with long lines (over viewport width)
ta10 = widget.Textarea({"lines": ["This is a very long line that exceeds viewport width"], "height": 3}, {})
layout.LayoutVertical(ta10, 1, 1, 20, 3)
assert(ta10["_width"] == 20, "width should be 20")

# Test 11: Textarea cursor position calculation — visible case
# cursorRow=25, scrollY=20 → cursorScreenRow = 5 (visible in viewportH=10)
ta11 = widget.Textarea({"lines": manyLines8, "cursorRow": 25, "scrollY": 20, "height": 10}, {})
cursorScreenRow = ta11["props"]["cursorRow"] - ta11["props"]["scrollY"]
assert(cursorScreenRow >= 0, "cursor screen row should be >= 0")

# Test 12: Textarea with mixed line lengths
ta12 = widget.Textarea({"lines": ["Short", "A much longer line here", "Medium"], "height": 5}, {})
assert(ta12["props"]["lines"][0].len == 5, "first line length should be 5")
assert(ta12["props"]["lines"][1].len == 23, "second line length should be 23")

# Test 13: Textarea with empty lines list
ta13 = widget.Textarea({"lines": [], "placeholder": "Empty editor"}, {})
assert(ta13["props"]["lines"].len == 0, "lines should be empty")

# Test 14: Textarea scroll calculation — scroll should keep cursor visible
# If cursorRow = 5, scrollY = 0, viewportH = 10 → cursor is visible
ta14 = widget.Textarea({"lines": ["0", "1", "2", "3", "4", "5", "6"], "cursorRow": 5, "scrollY": 0, "height": 10}, {})
visible = ta14["props"]["cursorRow"] - ta14["props"]["scrollY"]
assert(visible >= 0, "cursor should be visible")
assert(visible < 10, "cursor should be within viewport")

# Test 15: Textarea with cursor at bottom edge
ta15 = widget.Textarea({"lines": ["0", "1", "2", "3", "4", "5", "6", "7", "8", "9"], "cursorRow": 9, "scrollY": 5, "height": 5}, {})
visible15 = ta15["props"]["cursorRow"] - ta15["props"]["scrollY"]
<: "Test 15: visible row: " + visible15 + "\n"

<: "All Textarea widget tests passed\n"
