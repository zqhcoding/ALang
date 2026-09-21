# Bug repro: isinstance(x, T) returns false when x is an instance of a
# SUBCLASS of T, although the builtin table says isinstance judges
# "whether x is an instance of t or one of its subclasses".
#
# Observed (see assert below):
#   isinstance(d, type(Animal())) == false   # d is a Dog, Dog extends Animal
#   isinstance(d, Dog) == false              # class-object argument rejected too
# Expected:
#   isinstance(d, type(Animal())) == true    # Dog is a subclass of Animal
#
# Exact-type checks (isinstance(d, type(d))) pass; only the subclass walk
# of the receiver's type descriptor is broken.

class Animal {
    function Speak() {
        return "..."
    }
}

class Dog(Animal) {
    function Speak() {
        return "woof"
    }
}

d = Dog()
assert(d.Speak() == "woof", "method inheritance works")
assert(isinstance(d, type(d)), "exact type check passes")
assert(isinstance(d, type(Animal())), "subclass instance passes isinstance of base")

<: "isinstance subclass cases passed\n"
