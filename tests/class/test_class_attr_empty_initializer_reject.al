#!al
# RED guard (silent class-attribute empty initializer): the class body
# below carries an attribute with an empty right-hand side. The desired
# contract is a compile-time rejection (module-level `x = }` already
# errors); today the class body accepts it silently and the attribute
# vanishes from ClassInfo, surfacing later as a far-from-source
# AttributeError. See the filed parser ticket for the bisection against
# the pre-window baseline (pre-existing, not a batch regression).
class A {
    x =
}
