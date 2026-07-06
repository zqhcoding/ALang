#!al
import logging

# Test log level constants
assert(logging.NOTSET == 0)
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

# Test getLevelName
assert(logging.getLevelName(10) == "DEBUG")
assert(logging.getLevelName(20) == "INFO")
assert(logging.getLevelName(30) == "WARNING")
assert(logging.getLevelName(40) == "ERROR")
assert(logging.getLevelName(50) == "CRITICAL")

# Test getLogger returns Logger with name attribute
logger = logging.getLogger("spec_test")
assert(logger.name == "spec_test")
assert(logger.level == logging.NOTSET)

# Test getEffectiveLevel (walks to root, default WARNING)
assert(logger.getEffectiveLevel() == logging.WARNING)

# Test setLevel
logger.setLevel(logging.DEBUG)
assert(logger.level == logging.DEBUG)

# Test isEnabledFor
assert(logger.isEnabledFor(logging.DEBUG) == true)
assert(logger.isEnabledFor(logging.INFO) == true)
assert(logger.isEnabledFor(logging.WARNING) == true)
assert(logger.isEnabledFor(logging.ERROR) == true)
assert(logger.isEnabledFor(logging.CRITICAL) == true)

# Test addHandler + StreamHandler
handler = logging.StreamHandler()
handler.setLevel(logging.DEBUG)
logger.addHandler(handler)
logger.info("SPEC test info")

# Test Formatter
fmt = logging.Formatter()
fmt.set("%(levelname)s: %(message)s", void, "%")
handler.setFormatter(fmt)
logger.warning("SPEC test formatted warning")

# Test FileHandler
fh = logging.FileHandler()
fh.config("/tmp/spec_test_log.log", "w")
fh.setLevel(logging.DEBUG)
logger.addHandler(fh)
logger.error("SPEC test file error")
fh.close()

# Test convenience functions (root logger)
logging.warning("SPEC test root warning")
logging.error("SPEC test root error")

# Test basicConfig
logging.basicConfig(logging.ERROR, void, void, void, void)
root = logging.getLogger("")
assert(root.level == logging.ERROR)

# Test NullHandler
nullH = logging.NullHandler()
logger.addHandler(nullH)
logger.critical("SPEC test null handler")

# Test getLogger with hierarchy
parent = logging.getLogger("spec_parent")
child = logging.getLogger("spec_parent.child")
assert(child.parent == parent)

# Test addLevelName
logging.addLevelName(35, "FINE")
assert(logging.getLevelName(35) == "FINE")

# Test root logger
root = logging.getLogger("")
assert(root.name == "")

<: "PASS: logging SPEC tests\n"
