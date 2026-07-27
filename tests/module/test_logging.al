#!al
import logging
import fs
import time
import sys
import os

if sys.platform == "win32" {
    TMP = os.getEnv("TEMP") + "/"
} else {
    TMP = "/tmp/"
}

# Test level constants
assert(logging.NOTSET == 0)
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

# Test getLevelName
assert(logging.getLevelName(0) == "NOTSET")
assert(logging.getLevelName(10) == "DEBUG")
assert(logging.getLevelName(20) == "INFO")
assert(logging.getLevelName(30) == "WARNING")
assert(logging.getLevelName(40) == "ERROR")
assert(logging.getLevelName(50) == "CRITICAL")

# Test addLevelName
logging.addLevelName(25, "TRACE")
assert(logging.getLevelName(25) == "TRACE")

# Test legacy levelName and formatMessage
assert(logging.levelName(10) == "DEBUG")
msg = logging.formatMessage("test", logging.WARNING, "hello")
assert(msg == "[test] WARNING: hello")

# Test root convenience functions (should not crash, filtered by default WARNING)
logging.debug("root debug (filtered)")
logging.info("root info (filtered)")
logging.warning("root warning")
logging.error("root error")
logging.critical("root critical")

# Test getLogger
logger = logging.getLogger("test_app")
assert(logger.name == "test_app")
assert(logger.level == logging.NOTSET)

# Test getEffectiveLevel (walks up to root which is WARNING)
assert(logger.getEffectiveLevel() == logging.WARNING)

# Test setLevel
logger.setLevel(logging.DEBUG)
assert(logger.level == logging.DEBUG)
assert(logger.getEffectiveLevel() == logging.DEBUG)

# Test isEnabledFor
assert(logger.isEnabledFor(logging.DEBUG) == true)
assert(logger.isEnabledFor(logging.INFO) == true)
assert(logger.isEnabledFor(logging.CRITICAL) == true)
logger.setLevel(logging.ERROR)
assert(logger.isEnabledFor(logging.DEBUG) == false)
assert(logger.isEnabledFor(logging.WARNING) == false)
assert(logger.isEnabledFor(logging.ERROR) == true)
assert(logger.isEnabledFor(logging.CRITICAL) == true)

# Test addHandler + StreamHandler
logger.setLevel(logging.DEBUG)
handler = logging.StreamHandler()
handler.setLevel(logging.WARNING)
logger.addHandler(handler)
assert(logger.handlers().len == 1)
logger.info("info filtered by handler level (not shown)")
logger.warning("warning passes handler level filter")

# Test removeHandler
logger.removeHandler(handler)
assert(logger.handlers().len == 0)

# Test clearHandlers
logger.addHandler(handler)
logger.clearHandlers()
assert(logger.handlers().len == 0)

# Test Formatter % style
fmt = logging.Formatter()
fmt.set("%(levelname)s: %(message)s", "%H:%M:%S", "%")
record = {
    "name": "t", "level": 30, "levelname": "WARNING",
    "message": "hello", "created": 1000000.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}
result = fmt.format(record)
assert(result == "WARNING: hello")

# Test Formatter all fields
fmtAll = logging.Formatter()
fmtAll.set("%(name)s %(levelname)s %(message)s %(funcName)s %(lineno)d %(levelno)d %(filename)s", void, "%")
record2 = {
    "name": "app", "level": 40, "levelname": "ERROR",
    "message": "err", "created": 0.0, "asctime": "",
    "funcName": "main", "lineno": 42, "pathname": "/tmp/test.al", "filename": "test.al"
}
r = fmtAll.format(record2)
assert(r.contains("app"))
assert(r.contains("ERROR"))
assert(r.contains("err"))
assert(r.contains("main"))
assert(r.contains("42"))
assert(r.contains("40"))
assert(r.contains("test.al"))

# Test Formatter { style
fmtBrace = logging.Formatter()
fmtBrace.set("{levelname}: {message}", void, "{")
assert(fmtBrace.format(record) == "WARNING: hello")

# Test Formatter $ style
fmtDollar = logging.Formatter()
fmtDollar.set("$levelname: $message", void, "$")
assert(fmtDollar.format(record) == "WARNING: hello")

# Test Formatter ${} style
fmtDollar2 = logging.Formatter()
fmtDollar2.set("${levelname}: ${message}", void, "$")
assert(fmtDollar2.format(record) == "WARNING: hello")

# Test Formatter usesTime
assert(fmt.usesTime() == false)
fmtTime = logging.Formatter()
fmtTime.set("%(asctime)s %(message)s", void, "%")
assert(fmtTime.usesTime() == true)
fmtTime.format(record)
assert(record["asctime"] != "")

# Test Handler default format
h = logging.StreamHandler()
result = h.format(record)
assert(result == "[t] WARNING: hello")

# Test Handler setFormatter
h.setFormatter(fmt)
assert(h.format(record) == "WARNING: hello")

# Test NullHandler
nullH = logging.NullHandler()
nullH.setLevel(logging.DEBUG)
nullH.handle(record)
assert(true)

# Test FileHandler
fh = logging.FileHandler()
fh.config(TMP + "test_log_result.log", "w")
fh.setLevel(logging.DEBUG)
fh.setFormatter(fmt)
rec = {"name": "x", "level": 20, "levelname": "INFO", "message": "file test", "created": 0.0, "asctime": "", "funcName": "", "lineno": 0, "pathname": "", "filename": ""}
fh.handle(rec)
fh.close()
content = fs.readFile(TMP + "test_log_result.log")
assert(content.contains("file test"))

# Test RotatingFileHandler
rfh = logging.RotatingFileHandler()
rfh.config(TMP + "test_rotate_result.log", "w", 200, 3)
rfh.setLevel(logging.DEBUG)
rfh.handle(rec)
rfh.close()
assert(fs.exists(TMP + "test_rotate_result.log"))

# Test TimedRotatingFileHandler
tfh = logging.TimedRotatingFileHandler()
tfh.config(TMP + "test_timed_result.log", "s", 1, 3, false)
tfh.setLevel(logging.DEBUG)
tfh.handle(rec)
time.sleep(1.5)
tfh.handle(rec)
tfh.close()
assert(fs.exists(TMP + "test_timed_result.log"))

# Test Logger hierarchy
parent = logging.getLogger("a")
child = logging.getLogger("a.b")
assert(child.parent == parent)
grandchild = logging.getLogger("a.b.c")
assert(grandchild.parent == child)

# Test propagation
child.setLevel(logging.DEBUG)
child.addHandler(logging.NullHandler())
grandchild.setLevel(logging.DEBUG)
grandchild.info("test propagation (no crash)")

# Test propagation disabled
child.propagate = false
grandchild.info("test no propagation (no crash)")
child.propagate = true

# Test disabled logger
grandchild.disabled = true
grandchild.warning("should not appear (disabled)")
grandchild.disabled = false

# Test basicConfig
logging.basicConfig(logging.ERROR, void, void, void, void)
root2 = logging.getLogger("")
assert(root2.level == logging.ERROR)

# Test getLogger root
root = logging.getLogger("")
assert(root.name == "")

# Test disabled
logger2 = logging.getLogger("disabled_test")
logger2.disabled = true
logger2.warning("should be silent")

<: "PASS: logging module comprehensive tests\n"
