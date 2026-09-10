#!al
# Regression guard: Unicode identifiers.
#
# SPEC (overview "标识符命名规则" + §28.1) declares Unicode letters supported
# in identifiers (UTF-8 multi-byte sequences; keywords stay ASCII). The
# implementation rejects them: MatchName (lang/c/lexer/identifier.h:23-43)
# only accepts [a-zA-Z0-9_], so any non-ASCII byte falls through to the
# lexer's "unrecognized character" fatal path (lexer.cc:349-353).
#
# TODO: mismatch — spec says Unicode identifiers are supported, but the
# implementation rejects them. This guard runs once the lexer accepts
# UTF-8 identifier characters (see AGENTS.md "TODO: Support Unicode").

# Unicode letter as the first character
π = 3
assert(π == 3)

# Unicode letter after an ASCII lead
xα = 5
assert(xα == 5)

# CJK identifiers
函数 = 7
assert(函数 == 7)

# mixed ASCII + digits + Unicode
a1β_c = 9
assert(a1β_c == 9)

# Unicode identifier in an expression and as a function name
function 平方(n) {
  return n * n
}
assert(平方(6) == 36)
assert(函数 + xα + 平方(1) == 13)

# case sensitivity still holds (different codepoints are different names)
Π = 4
assert(π == 3 && Π == 4)

<: "unicode identifier PASS"
