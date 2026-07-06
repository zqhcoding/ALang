#!al
import logging

logging.debug("debug message")
logging.info("info message")
logging.warning("warning message")
logging.error("error message")
logging.critical("critical message")

root = logging.getLogger("")
assert(root.name == "")
assert(root.level == logging.WARNING)
assert(root.handlers().len >= 1)

<: "PASS: root logger tests\n"
