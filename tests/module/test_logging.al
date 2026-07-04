#!al
import logging

# Test level constants
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

# Test levelName helper
assert(logging.levelName(logging.DEBUG) == "DEBUG")
assert(logging.levelName(logging.INFO) == "INFO")
assert(logging.levelName(logging.WARNING) == "WARNING")
assert(logging.levelName(logging.ERROR) == "ERROR")
assert(logging.levelName(logging.CRITICAL) == "CRITICAL")

# Test formatMessage helper
msg = logging.formatMessage("test", logging.WARNING, "hello")
assert(msg == "[test] WARNING: hello")

# Test root logger convenience functions
logging.warning("warning from root")
logging.error("error from root")

# Test named logger via getLogger
logger = logging.getLogger("myapp")
assert(logger["name"] == "myapp")
assert(logger["level"] == logging.WARNING)

# Test named logger output
logging.namedLog("named", logging.INFO, "info from named")

<: "PASS: logging module comprehensive tests\n"
