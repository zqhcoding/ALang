#!al
import logging

parent = logging.getLogger("a")
child = logging.getLogger("a.b")
assert(child.parent == parent)

grandchild = logging.getLogger("a.b.c")
assert(grandchild.parent == child)

deep = logging.getLogger("x.y.z.w")
assert(deep.parent == logging.getLogger("x.y.z"))
assert(deep.parent.parent == logging.getLogger("x.y"))
assert(deep.parent.parent.parent == logging.getLogger("x"))

root = logging.getLogger("")
x = logging.getLogger("x")
assert(x.parent == root)

parent.setLevel(logging.ERROR)
nephew = logging.getLogger("a.c")
assert(nephew.level == logging.NOTSET)
assert(nephew.getEffectiveLevel() == logging.ERROR)

assert(logging.getLogger("a.c.d").getEffectiveLevel() == logging.ERROR)

child.setLevel(logging.DEBUG)
childHandler = logging.NullHandler()
child.addHandler(childHandler)
grandchild.setLevel(logging.DEBUG)
grandchild.info("propagated message")

child.propagate = false
grandchild.info("non-propagated message")
child.propagate = true

<: "PASS: hierarchy tests\n"
