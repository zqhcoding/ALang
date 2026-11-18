#!al
# Direct call missing a required argument must carry the call-site position:
# the error renders file:line:col plus a caret pointing at the call expression.
function Greet(name, greeting) {
  return %"{greeting}, {name}!"
}

Greet("ALang")
