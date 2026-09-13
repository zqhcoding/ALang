#!al
# Parser: bare expression statements. Any expression may appear in
# statement position; its value is evaluated and discarded.

counter = 0

function SideEffect() {
  extern counter
  counter += 1
  return 99
}

# literal expression statements
1 + 2
"just a string"
42 * 1

# bare identifier statement (variable already defined)
defined = 7
defined

# call statement discards the return value
SideEffect()
assert(counter == 1)

# parenthesized expression statement
(4 + 4)

<: "expression statement PASS"
