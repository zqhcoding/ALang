#!al
import logging

assert(logging.NOTSET == 0)
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

assert(logging.getLevelName(0) == "NOTSET")
assert(logging.getLevelName(10) == "DEBUG")
assert(logging.getLevelName(20) == "INFO")
assert(logging.getLevelName(30) == "WARNING")
assert(logging.getLevelName(40) == "ERROR")
assert(logging.getLevelName(50) == "CRITICAL")
assert(logging.getLevelName(99) == "Level 99")

logging.addLevelName(35, "FINE")
assert(logging.getLevelName(35) == "FINE")

logging.addLevelName(35, "TRACE")
assert(logging.getLevelName(35) == "TRACE")

logging.addLevelName(10, "DBG")
assert(logging.getLevelName(10) == "DBG")

<: "PASS: level tests\n"
