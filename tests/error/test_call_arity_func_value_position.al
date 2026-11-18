#!al
# Calling through a function value missing a required argument must carry the
# call-site position: file:line:col plus a caret pointing at the call expression.
function Greet(name, greeting) {
  return %"{greeting}, {name}!"
}

fn = Greet
fn("ALang")
