# VM Bug Reproduction: inherited empty method after return-value method
#
# When a base class defines a method with `return` followed by
# an empty method body, calling the inherited empty method
# on a child instance crashes with "stack is empty".
#
# Expected: clean exit (all assertions pass)
# Actual:   "error: stack is empty. fail to pop top."
#
# Workaround: add any statement to the empty body, e.g.:
#   method done() { x = 1 }

class Base {
    method getX() {
        return 42
    }
    # Empty body — triggers the bug when inherited
    method done() {
    }
}

class Child(Base) {
}

c = Child()
x = c.getX()
assert(x == 42)

# This call crashes: "stack is empty. fail to pop top."
c.done()

<: "PASS: bug not reproduced (may have been fixed)\n"