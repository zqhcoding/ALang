#!al
# Guard: multi-line string continuation lines scan for the closing quote
# with the same escape-awareness as the first line. The old continuation
# scan was a blind strchr, so a \" inside the continuation terminated the
# string mid-content and the tail re-lexed as code tokens.

a = "line1
  still \" quoted
  tail"
assert(a == "line1\n  still \" quoted\n  tail", %"continuation escape must stay string content, saw {str(a)}")
assert(len(a) == 29, %"escaped quote in the continuation keeps its backslash semantics, saw {len(a)}")

b = 'first
  it\'s fine
  done'
assert(b == "first\n  it's fine\n  done", %"single-quote continuation handles \' too, saw {str(b)}")

# A quote-containing interpolation expression inside an f-string: the brace
# matcher is quote-aware, and the extracted expression re-lexes verbatim
# (escapes intact). The old matcher closed at the } inside the string, and
# the extraction stripped \" backslashes into m["a"b"].
m = {"a\"b": 5}
v = %"v {m["a\"b"]}"
assert(v == "v 5", %"quoted key with an escaped quote must interpolate, saw {str(v)}")

d = {"dim": true}
k = %"k {d["dim"]}"
assert(k == "k true", %"quoted key without escapes must interpolate, saw {str(k)}")

plain = 41
w = %"w {plain}"
assert(w == "w 41", %"plain interpolation must keep working, saw {str(w)}")

print("multiline string and f-string scanning guard complete")
