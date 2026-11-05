#!al
# Guard (SPEC section 6, dict literals): a dict literal is a single
# expression; newlines inside the braces are layout, not separators.
# Breaking a key-value pair right after the colon must parse exactly
# like the same code on one line.
#
# Current behavior (pinned by the .expected file, issue_265): the parse
# derails and dies later with a misleading token error at the closing
# brace, e.g. for
#     d = {"k":
#         "v"}
# it reports "can not handle token: [Separator: }]" instead of either
# accepting the layout or pointing at the real spot. The same break
# after a comma inside braces parses fine, so the grammar is
# newline-sensitive in a way the bracket-depth rule does not cover.
#
# Expected after the fix: all three assignments parse and evaluate, the
# .expected file goes away, and this guard turns green.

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
