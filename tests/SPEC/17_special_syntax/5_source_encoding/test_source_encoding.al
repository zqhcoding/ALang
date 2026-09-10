#!al
# SPEC §17.5: 源文件编码 (source file encoding)
#
# Testable claims:
# - source is UTF-8; string literals / f-strings / comments are byte-
#   transparent to UTF-8 content
# - a leading UTF-8 BOM is skipped by the lexer -> currently RED, guarded
#   by tests/lexer/test_utf8_bom.al; not re-asserted here so
#   this SPEC test stays green until the fix lands
# - BOM + shebang coexistence -> same regression guard covers the byte shape

# UTF-8 content inside a string literal: single codepoints
s = "héllo中"
assert(s.len == 6)

# UTF-8 content inside an f-string
v = 1
assert(%"中{v}文" == "中1文")

# UTF-8 content inside comments: 源文件里的中文注释
x = 1  # 行尾注释 é
assert(x == 1)

<: "source encoding PASS"
