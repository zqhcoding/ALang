#!al
import logging

logger = logging.getLogger("handlers_test")
logger.setLevel(logging.DEBUG)

assert(logger.handlers().len == 0)

h1 = logging.NullHandler()
logger.addHandler(h1)
assert(logger.handlers().len == 1)

h2 = logging.NullHandler()
logger.addHandler(h2)
assert(logger.handlers().len == 2)

logger.removeHandler(h1)
assert(logger.handlers().len == 1)
assert(logger.handlers()[0] == h2)

h3 = logging.NullHandler()
logger.addHandler(h3)
logger.clearHandlers()
assert(logger.handlers().len == 0)

s1 = logging.StreamHandler()
s1.setLevel(logging.DEBUG)
s2 = logging.StreamHandler()
s2.setLevel(logging.INFO)
logger.addHandler(s1)
logger.addHandler(s2)
logger.info("multiple handlers")

logger.clearHandlers()
h5 = logging.StreamHandler()
h5.setLevel(logging.ERROR)
logger.addHandler(h5)
logger.warning("should be filtered by handler level")
logger.error("should pass handler level filter")
logger.critical("should pass handler level filter")

<: "PASS: handler tests\n"
