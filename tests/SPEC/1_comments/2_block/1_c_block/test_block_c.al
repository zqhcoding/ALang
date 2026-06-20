#!al

# §1.2.1: /*...*/ block comments

/* single line block comment */
x = 5 /* inline comment */ + 3
assert(x == 8)
<: "PASS: /* inline */ comment\n"

/*
   multi-line
   block comment
*/
y = 10
assert(y == 10)
<: "PASS: /* multi-line */ block comment\n"
