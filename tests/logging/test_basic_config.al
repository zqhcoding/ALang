#!al
import logging

logging.basicConfig(logging.ERROR, void, void, void, void)
root = logging.getLogger("")
assert(root.level == logging.ERROR)

root2 = logging.getLogger("")
assert(root2.level == logging.ERROR)

handlerCount = root.handlers().len
logging.basicConfig(logging.DEBUG, void, void, void, void)
assert(root.level == logging.DEBUG)
assert(root.handlers().len == handlerCount)

<: "PASS: basicConfig tests\n"
