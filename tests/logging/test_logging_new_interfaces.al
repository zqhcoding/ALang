# SPEC §12.4.1: logging new interfaces - shutdown, lastResort
# TODO: impl pending - all tests RED until new interfaces are implemented
import logging

# Test 1: logging.shutdown closes all handlers (should not throw)
# Set up a logger with a handler first
logger = logging.getLogger("test_shutdown")
logger.setLevel(logging.DEBUG)
fh = logging.FileHandler()
fh.config("/tmp/test_logging_shutdown.log", "w")
logger.addHandler(fh)
logger.info("message before shutdown")

# shutdown should close all handlers
logging.shutdown()
# After shutdown, the file should be closed and flushed
# Calling shutdown again should not throw (idempotent)
logging.shutdown()

# Test 2: logging.lastResort is a handler (StreamHandler fallback)
# When a logger has no handlers, lastResort is used as fallback
assert(logging.lastResort != void, "lastResort should not be void")
# It should be a handler object (with setLevel, emit methods)
lr = logging.lastResort
assert(type(lr).name == "object" || type(lr).name == "dict" || type(lr).name == "_LastResort", "lastResort should be a handler object")

# Test 3: verify lastResort works as fallback
# Create a logger with no handlers
orphanLogger = logging.getLogger("test.lastresort")
orphanLogger.setLevel(logging.DEBUG)
assert(orphanLogger.handlers().len == 0, "orphan logger should have no handlers")
# Logging to orphan should use lastResort (not silently drop)
orphanLogger.info("this should use lastResort")

# Cleanup
import fs
fs.removeFile("/tmp/test_logging_shutdown.log")

print("test_logging_new_interfaces: all tests passed")
