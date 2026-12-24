# Guard: time.strftime passes non-ASCII UTF-8 literal bytes in the format
# through unchanged, with the directives around them still working. All
# assertions are timezone-independent: literal-only formats must round-trip
# exactly, and directive output is compared against the ASCII rendering of
# the same timestamp.
import time

ts = time.time()

# A literal-only multibyte format round-trips exactly (the Windows CRT
# strftime rejects multibyte literals and rendered this empty).
lit = time.strftime("年月日", ts)
assert(lit == "年月日", %"multibyte literals pass through unchanged, got: {lit}")

# Directives keep working next to multibyte literals: the decorated
# rendering must equal the ASCII rendering of the same timestamp wrapped
# in the same literals.
asciiHms = time.strftime("%H:%M:%S", ts)
deco = time.strftime("【%H:%M:%S】", ts)
assert(deco == "【" + asciiHms + "】", %"directives work beside multibyte literals, got: {deco}")

# A zh-style date pattern keeps its shape: a 4-digit year plus 2-digit
# month and day separated by the literal characters.
d = time.strftime("%Y年%m月%d日", ts)
assert(d.len == 11, %"zh date pattern keeps its shape, got: {d}")
assert(d[4] == "年", %"year-month separator survives, got: {d}")
assert(d[7] == "月", %"month-day separator survives, got: {d}")
assert(d[10] == "日", %"trailing literal survives, got: {d}")

# Pure-ASCII formats with literals keep working (they ride the same
# rendering path once the format validates as UTF-8).
y = time.strftime("%Y", ts)
mixed = time.strftime("abc%Ydef", ts)
assert(mixed == "abc" + y + "def", %"ASCII literals keep working, got: {mixed}")

print("test_time_strftime_multibyte_literals: PASS")
