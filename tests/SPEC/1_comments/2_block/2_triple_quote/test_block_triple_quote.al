#!al

# §1.2.2: '''...''' / """...""" triple-quote block comments

'''SKIP
function skipped_code() {
  return 42
}
'''

# The function inside ''' should not be defined.
# If skipped_code existed, this would be 42, but it should fail (name lookup)
# So we just verify that normal code after the triple-quote block works.
x = 10
assert(x == 10)
<: "PASS: ''' triple-quote block comment\n"""

# Triple-double-quote works the same way
"""跳过
for i : [1, 2, 3] {
  process(i)
}
"""
y = 20
assert(y == 20)
<: "PASS: \"\"\" triple-quote block comment\n"
