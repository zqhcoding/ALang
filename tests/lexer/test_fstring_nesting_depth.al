#!al
# Guard: deeply nested f-string interpolations hit the shared parser
# nesting limit with a clean diagnostic instead of overflowing the
# native stack (each level builds a sub-lexer that re-enters the
# expansion recursion).
x = %"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{%"{2}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"}"
print(x)
