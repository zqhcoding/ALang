#!al
# Guard (SPEC 4.11.7): newlines inside the dict literal are
# layout, including right after the key-value colon. The lexer's indent
# machinery used to capture the trailing colon as a Python-style block
# start and inject a phony `}` on the later dedent, which derailed the
# parse into a misleading "can not handle token: [Separator: }]" far from
# the real site. The lexer now keeps indent handling off while any bracket
# is open, so all three assignments parse and evaluate like their
# single-line spellings.

d1 = {"k":
    "v"}
d2 = {"outer": {"uri":
    "file:///a"}}
d3 = {
    "k": "v",
    "j": "w"}

if d1["k"] != "v" {
    exit(1)
}
if d2["outer"]["uri"] != "file:///a" {
    exit(1)
}
if d3["j"] != "w" {
    exit(1)
}
<: "PASS: parser dict newline after colon"
