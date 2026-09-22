# Lib for the cross-module initializer form tests: a two-attribute inner
# class and a four-attribute box class, so mixed positional + named lists
# and inline class-construction arguments both have room to bind.

class Inner {
    a = 0
}

class Box {
    value = 0
    tag = "d"
    extra = 0
    owner = ""
}
