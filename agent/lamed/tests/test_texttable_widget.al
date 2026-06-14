import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout

# Test 1: TextTable factory — verify all props
tt1 = widget.TextTable({}, {})
<: "Test 1: TextTable type: " + tt1["type"] + "\n"
<: "  headers: " + tt1["props"]["headers"].len + "\n"
<: "  rows: " + tt1["props"]["rows"].len + "\n"
<: "  border: " + tt1["props"]["border"] + "\n"
<: "  colWidths: " + tt1["props"]["colWidths"].len + "\n"
<: "  children.len: " + tt1["children"].len + "\n"

# Test 2: TextTable factory with headers and rows
headers = ["Name", "Age", "City"]
rows = [["Alice", "30", "NYC"], ["Bob", "25", "LA"], ["Carol", "35", "SF"]]
tt2 = widget.TextTable({"headers": headers, "rows": rows}, {})
<: "Test 2: headers len: " + tt2["props"]["headers"].len + "\n"
<: "  rows len: " + tt2["props"]["rows"].len + "\n"
assert(tt2["props"]["headers"].len == 3, "should have 3 headers")
assert(tt2["props"]["rows"].len == 3, "should have 3 rows")

# Test 3: TextTable layout
layout.LayoutVertical(tt2, 1, 1, 40, 10)
<: "Test 3: _x: " + tt2["_x"] + "\n"
<: "  _width: " + tt2["_width"] + "\n"
assert(tt2["_x"] == 1, "x should be 1")

# Test 4: _ComputeColWidths — verify width calculation
# Import render module to access _ComputeColWidths
import ../agent/tui/render as rnd
h4 = ["Name", "Age", "City"]
r4 = [["Alice", "30", "NYC"], ["Bob", "25", "LA"]]
widths4 = rnd.ComputeColWidths(h4, r4)
<: "Test 4: colWidths: " + widths4.len + "\n"
assert(widths4.len == 3, "should have 3 column widths")
assert(widths4[0] == 5, "Name column width should be 5 (Alice)")
assert(widths4[1] == 3, "Age column width should be 3")
assert(widths4[2] == 4, "City column width should be 4 (City header)")

# Test 5: _ComputeColWidths — empty headers
h5 = []
r5 = [["x", "y"]]
widths5 = rnd.ComputeColWidths(h5, r5)
assert(widths5.len == 2, "should have 2 columns from rows")
assert(widths5[0] == 1, "x column width should be 1")

# Test 6: _ComputeColWidths — long content dominates
h6 = ["Short"]
r6 = [["VeryLongContent"]]
widths6 = rnd.ComputeColWidths(h6, r6)
assert(widths6[0] == 15, "should use longest content width")

# Test 7: _PadCell — left align
cell7 = rnd.PadCell("Hi", 6, "left")
assert(cell7 == "Hi    ", "left align should pad on right")

# Test 8: _PadCell — right align
cell8 = rnd.PadCell("Hi", 6, "right")
assert(cell8 == "    Hi", "right align should pad on left")

# Test 9: _PadCell — center align
cell9 = rnd.PadCell("Hi", 6, "center")
assert(cell9 == "  Hi  ", "center align should pad both sides")

# Test 10: _PadCell — already full width
cell10 = rnd.PadCell("123456", 6, "left")
assert(cell10 == "123456", "no padding when text fills width")

# Test 11: TextTable with no border
tt11 = widget.TextTable({"headers": ["A", "B"], "rows": [["1", "2"]], "border": false}, {})
assert(tt11["props"]["border"] == false, "border should be false")

# Test 12: TextTable with custom colAlign
tt12 = widget.TextTable({"headers": ["Num", "Text"], "rows": [["1", "abc"]], "colAlign": ["right", "left"]}, {})
assert(tt12["props"]["colAlign"].len == 2, "should have 2 alignment specs")

# Test 13: TextTable with custom colWidths
tt13 = widget.TextTable({"headers": ["A", "B"], "rows": [["x", "y"]], "colWidths": [10, 15]}, {})
assert(tt13["props"]["colWidths"][0] == 10, "colWidth 0 should be 10")
assert(tt13["props"]["colWidths"][1] == 15, "colWidth 1 should be 15")

# Test 14: TextTable with custom headerStyle
tt14 = widget.TextTable({"headers": ["Col"], "rows": [["val"]], "headerStyle": {"bold": true, "fg": ansi.RGB(86, 156, 214)}}, {})
hs14 = tt14["props"]["headerStyle"]
assert(hs14.get("bold", false) == true, "headerStyle should have bold")

# Test 15: TextTable with empty rows
tt15 = widget.TextTable({"headers": ["H1", "H2"], "rows": []}, {})
assert(tt15["props"]["rows"].len == 0, "rows should be empty")

<: "All TextTable widget tests passed\n"
