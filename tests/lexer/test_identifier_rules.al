#!al
# Stage 3 lexer: identifier rules (SPEC overview "标识符命名规则" + §28.1)
# - [a-zA-Z_][a-zA-Z0-9_]*, case-sensitive, `_` may lead, digits may follow
# - keyword-PREFIX identifiers are valid (keyword match requires exact token)
# - Unicode identifiers follow the SPEC (UTF-8/XID letter classes; see
#   tests/lexer/test_unicode_identifier.al)

# case sensitivity: foo and Foo are different variables
foo = 1
Foo = 2
assert(foo == 1)
assert(Foo == 2)

# leading underscore, double underscore, trailing underscore
_alpha = 10
__internal = 20
trail_ = 30
assert(_alpha + __internal + trail_ == 60)

# digits allowed after the first char, including leading-underscore digits
x1 = 1
x2x = 2
x_3 = 3
_4th = 4
assert(x1 + x2x + x_3 + _4th == 10)

# keyword prefixes are plain identifiers
ifx = 5
notX = 6
void1 = 7
for2 = 8
while_x = 9
return_ = 10
extern_ = 11
assert(ifx + notX + void1 + for2 + while_x + return_ + extern_ == 56)

# underscore-only and long identifiers (180 chars) are accepted
_ = 100
aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa = 77
assert(_ == 100)
assert(aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa_aaaa == 77)

# identifier used as function name and class-ish naming still lexes
function PascalCase(n) {
  return n + 1
}
assert(PascalCase(41) == 42)

<: "identifier rules PASS"
