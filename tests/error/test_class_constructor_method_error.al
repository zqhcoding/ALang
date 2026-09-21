#!al
# Guiding error: a method cannot share its class's name. Objects are
# constructed through attribute initializers and the initializer call
# (SPEC 7.2); no method runs during construction, so a class-name method
# reads like a constructor that would never run -- rejected at definition.
class Box {
    value = 0

    function Box(v) {
        value = v
    }
}
