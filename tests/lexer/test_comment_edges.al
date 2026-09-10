#!al
# Stage 3 lexer: comment edge cases (SPEC §1.1, §1.2, §16.1.7-16.1.9)
# - /*...*/ does NOT nest: the FIRST */ closes it
# - triple quotes work inline in expressions
# - '' and "" are empty strings, NOT comment starts
# - four quotes ('''' / """") open a triple-quote comment plus a stray quote
#   -> unclosed-comment error (guarded in test_four_quotes_unclosed.expected)

# block comment does not nest: first */ closes, " + 3" is real code
x = 5 /* /* still comment */ + 3
assert(x == 8)

# inline block comment between operands
y = 10 /* mid */ + 1
assert(y == 11)

# inline single-line triple-quote comment between operands
z = 5 '''cmt''' + 3
assert(z == 8)
w = 5 """cmt""" + 3
assert(w == 8)

# '' and "" are empty string literals, not comments
s1 = ''
s2 = ""
assert(s1.len == 0)
assert(s2.len == 0)

# a string containing two quotes in a row is still a string
s3 = "it''s"
assert(s3.len == 5)

# line comments: # and // are equivalent, may trail code
a = 1 # trailing comment
b = 2 // trailing c++-style comment
assert(a + b == 3)

# comment block spanning lines then code resumes
/*
multi
line
block
*/
c = 3
assert(c == 3)

<: "comment edges PASS"
