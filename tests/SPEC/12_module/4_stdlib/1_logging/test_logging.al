#!al
import logging

# Test log level constants
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

# Test levelName helper
assert(logging.levelName(10) == "DEBUG")
assert(logging.levelName(20) == "INFO")
assert(logging.levelName(30) == "WARNING")
assert(logging.levelName(40) == "ERROR")
assert(logging.levelName(50) == "CRITICAL")

# Test convenience functions emit output (checked visually)
logging.warning("SPEC test warning")
logging.error("SPEC test error")

# Test getLogger returns dict with expected keys
logger = logging.getLogger("spec_test")
assert(logger["name"] == "spec_test")

<: "PASS: logging SPEC tests"
