#!al
# Guard: octal escape above \377 -> octal escape value out of range error
# (lang/c/lexer/lexer.cc UnescapeLiteral, octal case; 3 digits max and the
# value cap mirrors Python's \NNN limit).
x = "\400"
<: "unreachable"
