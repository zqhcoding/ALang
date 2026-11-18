#!al
# Method call missing a required argument must carry the call-site position:
# the error renders file:line:col plus a caret pointing at the call expression.
class Greeter {
  function Greet(name, greeting) {
    return %"{greeting}, {name}!"
  }
}

Greeter().Greet("ALang")
