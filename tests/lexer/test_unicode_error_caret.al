#!al
# Guard (caret alignment): terminal display-width caret alignment.
# The error span covers two CJK characters = 2 codepoints x 2 cells = 4
# terminal cells, while the byte span is 6 bytes. The caret line below
# (4 cells) pins the display-width rendering; note the harness matches
# fixed substrings, so this pins the shape rather than the exact cell
# count (a byte-based regression would still contain it -- the strict
# cell-count assertion lives in tests/ut/unicode/).

x = 函数.不存在
<: "unreachable"
