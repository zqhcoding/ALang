#!al
import logging

assert(logging.levelName(10) == "DEBUG")
assert(logging.levelName(20) == "INFO")
assert(logging.levelName(30) == "WARNING")
assert(logging.levelName(40) == "ERROR")
assert(logging.levelName(50) == "CRITICAL")

msg = logging.formatMessage("test", logging.WARNING, "hello")
assert(msg == "[test] WARNING: hello")
msg2 = logging.formatMessage("app", logging.ERROR, "error msg")
assert(msg2 == "[app] ERROR: error msg")

<: "PASS: helper tests\n"
