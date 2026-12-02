#!al
# Guard: a dedent to a width that matches no open indentation level (a
# 3-space line with 2- and 4-space blocks open) is a diagnostic. The old
# lexer popped one level and silently accepted, landing the statement in
# the wrong block (structure corruption: the closing print read a mixed
# value).
function outer():
  a = 1
  function inner():
    b = 2
   c = 3
  print(a)
print(outer())
