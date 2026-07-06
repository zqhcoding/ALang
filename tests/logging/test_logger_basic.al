#!al
import logging

logger = logging.getLogger("test_logger")
assert(logger.name == "test_logger")
assert(logger.level == logging.NOTSET)

assert(logger.getEffectiveLevel() == logging.WARNING)

logger.setLevel(logging.DEBUG)
assert(logger.level == logging.DEBUG)
assert(logger.getEffectiveLevel() == logging.DEBUG)

logger.setLevel(logging.ERROR)
assert(logger.level == logging.ERROR)
assert(logger.getEffectiveLevel() == logging.ERROR)

logger.setLevel(logging.WARNING)
assert(logger.isEnabledFor(logging.DEBUG) == false)
assert(logger.isEnabledFor(logging.INFO) == false)
assert(logger.isEnabledFor(logging.WARNING) == true)
assert(logger.isEnabledFor(logging.ERROR) == true)
assert(logger.isEnabledFor(logging.CRITICAL) == true)

logger.disabled = true
assert(logger.isEnabledFor(logging.WARNING) == false)
logger.disabled = false
assert(logger.isEnabledFor(logging.WARNING) == true)

logger.setLevel(logging.DEBUG)
handler = logging.NullHandler()
logger.addHandler(handler)
logger.log(logging.INFO, "direct log call")
logger.log(logging.DEBUG, "debug via log")
logger.log(logging.CRITICAL, "critical via log")

logger2 = logging.getLogger("test_logger")
assert(logger2 == logger)

logger3 = logging.getLogger("other_logger")
assert(logger3 != logger)

<: "PASS: logger basic tests\n"
