#!al
# Positive pins: forward reference used as a method-call entity.
# - `laterBound.method()` inside a class method compiles even though the
#   module binding is assigned further down the file (module statements run
#   in order) and resolves at runtime, exactly like a bare read of the name
# - an entity that never binds raises a catchable NameError at runtime
#   rather than failing compilation (SPEC 27.5.10)

class Echoer {
    method say(text) {
        return laterHandler.format(text)
    }
}

class LaterFormatter {
    method format(text) {
        return "echo: " + text
    }
}

g = Echoer()
laterHandler = LaterFormatter()
assert(g.say("hi") == "echo: hi", "forward-ref call entity must resolve after its binding executes")

caught = false
try {
    neverBound.handle(1)
    print("unreachable: neverBound.handle(1) must raise")
} catch e {
    caught = true
    assert(type(e).name == "NameError", "unresolved call entity must raise NameError, got " + type(e).name)
}
assert(caught, "unresolved call entity must raise a catchable NameError")

<: "PASS: forward reference call entity"
