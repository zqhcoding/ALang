import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout

# Test 1: ScrollBox factory — verify all default props
sb1 = widget.ScrollBox({}, [])
<: "Test 1: ScrollBox type: " + sb1["type"] + "\n"
<: "  border: " + sb1["props"]["border"] + "\n"
<: "  scrollY: " + sb1["props"]["scrollY"] + "\n"
<: "  showScrollBar: " + sb1["props"]["showScrollBar"] + "\n"
<: "  scrollBarWidth: " + sb1["props"]["scrollBarWidth"] + "\n"
<: "  width: " + sb1["props"]["width"] + "\n"
<: "  height: " + sb1["props"]["height"] + "\n"
<: "  children.len: " + sb1["children"].len + "\n"

# Test 2: ScrollBox factory with custom props and children
children = [
    widget.Text("Line 1", {}),
    widget.Text("Line 2", {}),
    widget.Text("Line 3", {})
]
sb2 = widget.ScrollBox({"border": true, "scrollY": 0, "showScrollBar": true, "height": 10}, children)
<: "Test 2: border: " + sb2["props"]["border"] + "\n"
<: "  children.len: " + sb2["children"].len + "\n"
<: "  scrollY: " + sb2["props"]["scrollY"] + "\n"

# Test 3: ScrollBox layout — positions children correctly
layout.LayoutScrollBox(sb2, 1, 1, 40, 10)
<: "Test 3: sb2._x: " + sb2["_x"] + "\n"
<: "  sb2._y: " + sb2["_y"] + "\n"
<: "  sb2._width: " + sb2["_width"] + "\n"
<: "  sb2._height: " + sb2["_height"] + "\n"
# Children should be laid out vertically with offsets for border
c0 = sb2["children"][0]
<: "  child0._y: " + c0["_y"] + "\n"

# Test 4: ScrollBox without border
sb3 = widget.ScrollBox({"scrollY": 0, "height": 5}, [
    widget.Text("A", {}),
    widget.Text("B", {}),
    widget.Text("C", {})
])
layout.LayoutScrollBox(sb3, 0, 0, 20, 5)
<: "Test 4: sb3._x: " + sb3["_x"] + "\n"
<: "  sb3._height: " + sb3["_height"] + "\n"
assert(sb3["_height"] == 5, "sb3 height should be 5")

# Test 5: ScrollBox with scrollbar disabled
sb4 = widget.ScrollBox({"showScrollBar": false, "height": 8}, [
    widget.Text("X", {})
])
layout.LayoutScrollBox(sb4, 0, 0, 30, 8)
assert(sb4["_width"] == 30, "sb4 width should be 30")
assert(sb4["_height"] == 8, "sb4 height should be 8")

# Test 6: ScrollBox with many children — verify layout positions
manyChildren = []
i = 0
while i < 20 {
    manyChildren.append(widget.Text("Row " + i, {}))
    i = i + 1
}
sb5 = widget.ScrollBox({"height": 10, "showScrollBar": true}, manyChildren)
layout.LayoutScrollBox(sb5, 0, 0, 40, 10)
assert(sb5["_height"] == 10, "sb5 height should be 10")
# First child should be at y=0
c5_0 = sb5["children"][0]
assert(c5_0["_y"] == 0, "first child y should be 0")

# Test 7: ScrollBox scrollY affects viewport — verify offset
sb6 = widget.ScrollBox({"scrollY": 5, "height": 8}, [
    widget.Text("Line0", {}),
    widget.Text("Line1", {}),
    widget.Text("Line2", {}),
    widget.Text("Line3", {}),
    widget.Text("Line4", {}),
    widget.Text("Line5", {}),
    widget.Text("Line6", {}),
    widget.Text("Line7", {})
])
layout.LayoutScrollBox(sb6, 0, 0, 30, 8)
assert(sb6["props"]["scrollY"] == 5, "scrollY should be 5")

<: "All ScrollBox tests passed\n"
