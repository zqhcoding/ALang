#!al
# Calling a zero-parameter function with one argument must carry the
# call-site position: the error renders file:line:col plus a caret pointing
# at the call expression.
function Greet() {
  return "hello"
}

Greet("ALang")
