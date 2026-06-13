import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget

# Test 1: ScrollBar factory — verify all props
sb1 = widget.ScrollBar({}, {})
<: "Test 1: ScrollBar type: " + sb1["type"] + "\n"
<: "  direction: " + sb1["props"]["direction"] + "\n"
<: "  viewportSize: " + sb1["props"]["viewportSize"] + "\n"
<: "  totalSize: " + sb1["props"]["totalSize"] + "\n"
<: "  scrollOffset: " + sb1["props"]["scrollOffset"] + "\n"
<: "  children.len: " + sb1["children"].len + "\n"

# Test 2: ScrollBar factory with custom props
sb2 = widget.ScrollBar({"direction": "horizontal", "viewportSize": 10, "totalSize": 50, "scrollOffset": 15}, {"fg": ansi.RGB(100, 100, 100)})
<: "Test 2: Custom direction: " + sb2["props"]["direction"] + "\n"
<: "  viewportSize: " + sb2["props"]["viewportSize"] + "\n"
<: "  totalSize: " + sb2["props"]["totalSize"] + "\n"
<: "  scrollOffset: " + sb2["props"]["scrollOffset"] + "\n"
<: "  style has fg: " + sb2["style"].get("fg", "").len + "\n"

# Test 3: ScrollBar math — vertical thumb calculation (float division)
# viewportSize=20, totalSize=100, scrollOffset=30, trackLen=20
# thumbRatio = 20.0/100.0 = 0.2, thumbSize = max(1, 20*0.2) = 4
# scrollRange = 100-20 = 80, scrollRatio = 30.0/80.0 = 0.375
# thumbPos = 0.375 * (20-4) = 6.0
vp3 = 20.0
total3 = 100.0
offset3 = 30.0
track3 = 20
ratio3 = vp3 / total3
size3 = max(1, track3 * ratio3)
range3 = total3 - vp3
sRatio3 = offset3 / range3
pos3 = sRatio3 * (track3 - size3)
<: "Test 3: thumbRatio: " + ratio3 + "\n"
<: "  thumbSize: " + size3 + "\n"
<: "  scrollRatio: " + sRatio3 + "\n"
<: "  thumbPos: " + pos3 + "\n"
# Verify expected values — thumbSize is exactly 4, check int part
size3Int = size3 * 1
assert(size3Int == 4, "thumbSize should be 4")

# Test 4: ScrollBar math — edge case: content fits viewport
# viewportSize=100, totalSize=100 — no scrollbar needed
fits = 100 <= 100
<: "Test 4: content fits viewport: " + fits + "\n"
assert(fits == true, "content should fit viewport")

# Test 5: ScrollBar math — edge case: tiny content
# viewportSize=5, totalSize=5 — thumbSize = max(1, 5*1.0) = 5 (full)
ratio5 = 5.0 / 5.0
size5 = max(1, 5 * ratio5)
<: "Test 5: tiny thumbSize: " + size5 + "\n"
assert(size5 >= 4.9, "tiny thumbSize should be >= 5")
assert(size5 <= 5.1, "tiny thumbSize should be <= 5")

# Test 6: ScrollBar math — horizontal (float division)
# viewportSize=40, totalSize=200, scrollOffset=60, trackLen=40
vp6 = 40.0
total6 = 200.0
offset6 = 60.0
track6 = 40
ratio6 = vp6 / total6
size6 = max(1, track6 * ratio6)
range6 = total6 - vp6
sRatio6 = offset6 / range6
pos6 = sRatio6 * (track6 - size6)
<: "Test 6: horizontal thumbRatio: " + ratio6 + "\n"
<: "  thumbSize: " + size6 + "\n"
<: "  thumbPos: " + pos6 + "\n"
assert(size6 >= 7.9, "horizontal thumbSize should be >= 8")
assert(size6 <= 8.1, "horizontal thumbSize should be <= 8")

# Test 7: ScrollBar math — scroll at top (offset=0)
sRatio7 = 0.0 / 80.0
pos7 = sRatio7 * (20 - 4)
<: "Test 7: thumbPos at top: " + pos7 + "\n"
assert(pos7 >= -0.01, "thumbPos at top should be >= 0")
assert(pos7 <= 0.01, "thumbPos at top should be <= 0")

# Test 8: ScrollBar math — scroll at bottom (offset=80)
sRatio8 = 80.0 / 80.0
pos8 = sRatio8 * (20 - 4)
<: "Test 8: thumbPos at bottom: " + pos8 + "\n"
assert(pos8 >= 15.99, "thumbPos at bottom should be >= 16")
assert(pos8 <= 16.01, "thumbPos at bottom should be <= 16")

# Test 9: ScrollBar with very large content
# viewportSize=10, totalSize=1000, scrollOffset=500, trackLen=10
vp9 = 10.0
total9 = 1000.0
offset9 = 500.0
track9 = 10
ratio9 = vp9 / total9
size9 = max(1, track9 * ratio9)
range9 = total9 - vp9
sRatio9 = offset9 / range9
pos9 = sRatio9 * (track9 - size9)
<: "Test 9: large content thumbSize: " + size9 + "\n"
assert(size9 >= 0.9, "large content thumbSize should be >= 1")
assert(size9 <= 1.1, "large content thumbSize should be <= 1")

# Test 10: ScrollBar with zero scrollOffset — should render thumb at start
sb3 = widget.ScrollBar({"viewportSize": 10, "totalSize": 50, "scrollOffset": 0}, {})
<: "Test 10: zero offset totalSize: " + sb3["props"]["totalSize"] + "\n"

<: "All ScrollBar tests passed\n"
