#!al

# function.al - function basics: default parameters, nested functions,
# and first-class function values.

function Bar() {
  hint1 = "Hello, World."
  hint2 = 'Hello, ALang.'

  <: hint1 + "\n"
  <: hint2 + "\n"
}

function Foo(x, y, z=0) {
  Bar()
  return (x - y) * 2
}

x = 6
y = 4
z = 2
<: Foo(x, y, z)   # call Foo directly
<: "\n"
<: Foo            # functions are values; printing one shows its identity
<: "\n"
