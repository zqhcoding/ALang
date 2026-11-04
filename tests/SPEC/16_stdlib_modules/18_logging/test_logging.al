#!al
# SPEC test for SPEC 16.18.1 logging module
# Every testable spec claim must be validated with assert()

import logging
import fs
import time

# ============================================================
# Level Constants (SPEC 16.18.1)
# ============================================================
assert(logging.NOTSET == 0)
assert(logging.DEBUG == 10)
assert(logging.INFO == 20)
assert(logging.WARNING == 30)
assert(logging.ERROR == 40)
assert(logging.CRITICAL == 50)

# ============================================================
# getLevelName / addLevelName
# ============================================================
assert(logging.getLevelName(0) == "NOTSET")
assert(logging.getLevelName(10) == "DEBUG")
assert(logging.getLevelName(20) == "INFO")
assert(logging.getLevelName(30) == "WARNING")
assert(logging.getLevelName(40) == "ERROR")
assert(logging.getLevelName(50) == "CRITICAL")
assert(logging.getLevelName(99) == "Level 99")

logging.addLevelName(35, "FINE")
assert(logging.getLevelName(35) == "FINE")
logging.addLevelName(10, "DBG")
assert(logging.getLevelName(10) == "DBG")

# ============================================================
# Legacy compatibility: levelName, formatMessage
# ============================================================
assert(logging.levelName(10) == "DBG")
assert(logging.levelName(20) == "INFO")
msg = logging.formatMessage("test", 30, "hello")
assert(msg == "[test] WARNING: hello")
msg2 = logging.formatMessage("app", 40, "err")
assert(msg2 == "[app] ERROR: err")

# ============================================================
# getLogger / Logger properties
# ============================================================
logger = logging.getLogger("spec_test")
assert(logger.name == "spec_test")
assert(logger.level == logging.NOTSET)
assert(logger.parent != void)

logger2 = logging.getLogger("spec_test")
assert(logger2 == logger)

# ============================================================
# Logger: setLevel / getEffectiveLevel / isEnabledFor
# ============================================================
logger.setLevel(logging.DEBUG)
assert(logger.level == logging.DEBUG)
assert(logger.getEffectiveLevel() == logging.DEBUG)

logger.setLevel(logging.ERROR)
assert(logger.level == logging.ERROR)
assert(logger.getEffectiveLevel() == logging.ERROR)

logger.setLevel(logging.WARNING)
assert(!logger.isEnabledFor(logging.DEBUG))
assert(!logger.isEnabledFor(logging.INFO))
assert(logger.isEnabledFor(logging.WARNING))
assert(logger.isEnabledFor(logging.ERROR))
assert(logger.isEnabledFor(logging.CRITICAL))

# disabled property
logger.disabled = true
assert(!logger.isEnabledFor(logging.WARNING))
logger.disabled = false
assert(logger.isEnabledFor(logging.WARNING))

# ============================================================
# Logger: addHandler / removeHandler / clearHandlers / handlers
# ============================================================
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

logger.clearHandlers()
assert(logger.handlers().len == 0)

# ============================================================
# Logger: log / debug / info / warning / error / critical
# ============================================================
logger.setLevel(logging.DEBUG)
nullH = logging.NullHandler()
logger.addHandler(nullH)
logger.log(logging.INFO, "direct log call")
logger.debug("debug msg")
logger.info("info msg")
logger.warning("warning msg")
logger.error("error msg")
logger.critical("critical msg")

# ============================================================
# Convenience functions (root logger)
# ============================================================
logging.debug("root debug")
logging.info("root info")
logging.warning("root warning")
logging.error("root error")
logging.critical("root critical")

# ============================================================
# Root logger
# ============================================================
root = logging.getLogger("")
assert(root.name == "")
assert(root.level == logging.WARNING)
assert(root.handlers().len >= 1)

# ============================================================
# Factory Functions
# ============================================================
f = logging.Formatter()
assert(f != void)
sh = logging.StreamHandler()
assert(sh != void)
fh = logging.FileHandler()
assert(fh != void)
nh = logging.NullHandler()
assert(nh != void)
rfh = logging.RotatingFileHandler()
assert(rfh != void)
tfh = logging.TimedRotatingFileHandler()
assert(tfh != void)
hh = logging.HTTPHandler()
assert(hh != void)
sockh = logging.SocketHandler()
assert(sockh != void)

# StreamHandler accepts an optional stream target; void/"" keep the default.
shOut = logging.StreamHandler("stdout")
assert(shOut != void)
shErr = logging.StreamHandler("stderr")
assert(shErr != void)
shKeep = logging.StreamHandler()
assert(shKeep.config("") == shKeep)
assert(shKeep.config(void) == shKeep)
badStream = false
try {
  shKeep.config("bogus")
} catch e : ValueError {
  badStream = true
}
assert(badStream, "invalid stream must raise ValueError")
badStreamType = false
try {
  shKeep.config(123)
} catch e : TypeError {
  badStreamType = true
}
assert(badStreamType, "non-str stream must raise TypeError")
badFactory = false
try {
  logging.StreamHandler("bogus")
} catch e : ValueError {
  badFactory = true
}
assert(badFactory, "StreamHandler factory must validate the stream")

# ============================================================
# Handler: setLevel / setFormatter / format / handle
# ============================================================
record = {
    "name": "spec", "level": 30, "levelname": "WARNING",
    "message": "handler test", "created": 1000000.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}
h = logging.StreamHandler()
assert(h.format(record) == "[spec] WARNING: handler test")

fmt = logging.Formatter()
fmt.set("%(message)s", void, "%")
h.setFormatter(fmt)
assert(h.format(record) == "handler test")

h.setLevel(logging.ERROR)
h.handle(record)
record["level"] = 40
record["levelname"] = "ERROR"
h.handle(record)

# A throwing custom formatter degrades to the built-in default line shape
# (including the "[name] " prefix) instead of propagating.
class BoomFormatter {
  method format(record) {
    throw Exception("boom")
  }
}
hb = logging.StreamHandler()
hb.setFormatter(BoomFormatter())
boomRec = {
  "name": "spec", "level": 30, "levelname": "WARNING",
  "message": "plain-fallback", "created": 0.0, "asctime": "",
  "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}
hb.handle(boomRec)
assert(boomRec["formatted"] == "[spec] WARNING: plain-fallback")

# ============================================================
# Formatter: set / usesTime / format (% / { / $ styles)
# ============================================================
frec = {
    "name": "t", "level": 30, "levelname": "WARNING",
    "message": "fmt", "created": 0.0, "asctime": "",
    "funcName": "main", "lineno": 10, "pathname": "/x/y.al", "filename": "y.al"
}

fmt1 = logging.Formatter()
fmt1.set("%(levelname)s: %(message)s", void, "%")
assert(fmt1.format(frec) == "WARNING: fmt")

fmt2 = logging.Formatter()
fmt2.set("%(name)s %(funcName)s %(filename)s %(lineno)d %(levelno)d", void, "%")
r2 = fmt2.format(frec)
assert(r2.contains("t"))
assert(r2.contains("main"))
assert(r2.contains("y.al"))
assert(r2.contains("10"))
assert(r2.contains("30"))

fmt3 = logging.Formatter()
fmt3.set("{levelname}: {message}", void, "{")
assert(fmt3.format(frec) == "WARNING: fmt")

fmt4 = logging.Formatter()
fmt4.set("$levelname: $message", void, "$")
assert(fmt4.format(frec) == "WARNING: fmt")

fmt5 = logging.Formatter()
fmt5.set("${levelname}: ${message}", void, "$")
assert(fmt5.format(frec) == "WARNING: fmt")

# usesTime
assert(!fmt1.usesTime())
fmt6 = logging.Formatter()
fmt6.set("%(asctime)s %(message)s", void, "%")
assert(fmt6.usesTime())

fmt7 = logging.Formatter()
fmt7.set("{asctime} {message}", void, "{")
assert(fmt7.usesTime())

fmt8 = logging.Formatter()
fmt8.set("$asctime $message", void, "$")
assert(fmt8.usesTime())
fmt9 = logging.Formatter()
fmt9.set("${asctime} ${message}", void, "$")
assert(fmt9.usesTime())

fmt10 = logging.Formatter()
fmt10.set("$message", void, "$")
assert(!fmt10.usesTime())

# asctime populated on format
fmt6.format(frec)
assert(frec["asctime"] != "")

# Formatter default _datefmt produces non-empty asctime
frec2 = {
    "name": "d", "level": 20, "levelname": "INFO",
    "message": "date", "created": 1000000.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}
fmt_default = logging.Formatter()
fmt_default.set("%(asctime)s %(message)s", void, "%")
fmt_default.format(frec2)
assert(frec2["asctime"] != "")

# ============================================================
# FileHandler: write / append
# ============================================================
fileFmt = logging.Formatter()
fileFmt.set("%(message)s", void, "%")

fileRec = {
    "name": "f", "level": 20, "levelname": "INFO",
    "message": "spec file write", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

fileH = logging.FileHandler()
fileH.config("/tmp/spec_fh_write.log", "w")
fileH.setLevel(logging.DEBUG)
fileH.setFormatter(fileFmt)
fileH.handle(fileRec)
fileH.close()
content = fs.readFile("/tmp/spec_fh_write.log")
assert(content.contains("spec file write"))

# Append mode
fileH2 = logging.FileHandler()
fileH2.config("/tmp/spec_fh_append.log", "w")
fileH2.setFormatter(fileFmt)
recA = fileRec
recA["message"] = "line1"
fileH2.handle(recA)
fileH2.close()

fileH3 = logging.FileHandler()
fileH3.config("/tmp/spec_fh_append.log", "a")
fileH3.setFormatter(fileFmt)
recB = fileRec
recB["message"] = "line2"
fileH3.handle(recB)
fileH3.close()
content2 = fs.readFile("/tmp/spec_fh_append.log")
assert(content2.contains("line1"))
assert(content2.contains("line2"))

# ============================================================
# NullHandler
# ============================================================
nullHandler = logging.NullHandler()
nullHandler.setLevel(logging.DEBUG)
nullHandler.handle(record)
nullHandler.setLevel(logging.ERROR)
lowRec = record
lowRec["level"] = 10
nullHandler.handle(lowRec)

# ============================================================
# RotatingFileHandler
# ============================================================
rfhTest = logging.RotatingFileHandler()
rfhTest.config("/tmp/spec_rotate.log", "w", 50, 3)
rfhTest.setLevel(logging.DEBUG)
rfhTest.setFormatter(fileFmt)
i = 0
while i < 30 {
    rotRec = fileRec
    rotRec["message"] = "data" + str(i)
    rfhTest.handle(rotRec)
    i = i + 1
}
rfhTest.close()
assert(fs.exists("/tmp/spec_rotate.log"))
assert(fs.exists("/tmp/spec_rotate.log.1") == true)

# maxBytes=0: no rollover
rfhNoRot = logging.RotatingFileHandler()
rfhNoRot.config("/tmp/spec_rotate_noroll.log", "w", 0, 3)
rfhNoRot.setLevel(logging.DEBUG)
rfhNoRot.setFormatter(fileFmt)
rfhNoRot.handle(fileRec)
rfhNoRot.close()
assert(fs.exists("/tmp/spec_rotate_noroll.log"))

# ============================================================
# TimedRotatingFileHandler
# ============================================================
tfhTest = logging.TimedRotatingFileHandler()
tfhTest.config("/tmp/spec_timed.log", "s", 1, 3, false)
tfhTest.setLevel(logging.DEBUG)
tfhTest.setFormatter(fileFmt)
tfhTest.handle(fileRec)
time.sleep(1.5)
tfhTest.handle(fileRec)
tfhTest.close()
assert(fs.exists("/tmp/spec_timed.log"))

# ============================================================
# Hierarchy: dotted name parent creation
# ============================================================
parent = logging.getLogger("spec_p")
child = logging.getLogger("spec_p.c")
assert(child.parent == parent)

grandchild = logging.getLogger("spec_p.c.gc")
assert(grandchild.parent == child)

x = logging.getLogger("x")
assert(x.parent == root)

# ============================================================
# Propagation
# ============================================================
child.setLevel(logging.DEBUG)
childHandler = logging.NullHandler()
child.addHandler(childHandler)
grandchild.setLevel(logging.DEBUG)
grandchild.info("propagated")

child.propagate = false
grandchild.info("not propagated")
child.propagate = true

# ============================================================
# Effective Level from parent (NOTSET walks parent chain)
# ============================================================
parent.setLevel(logging.ERROR)
nephew = logging.getLogger("spec_p.n")
assert(nephew.level == logging.NOTSET)
assert(nephew.getEffectiveLevel() == logging.ERROR)
assert(logging.getLogger("spec_p.n.deep").getEffectiveLevel() == logging.ERROR)

# ============================================================
# disabled logger
# ============================================================
tempLog = logging.getLogger("temp_disabled")
tempLog.disabled = true
tempLog.warning("should be silent")
tempLog.disabled = false
tempLog.warning("should appear")

# ============================================================
# basicConfig
# ============================================================
logging.basicConfig(logging.ERROR)
rootCfg = logging.getLogger("")
assert(rootCfg.level == logging.ERROR)

# Second call: level is set again (no handler re-add)
handlerCount = rootCfg.handlers().len
logging.basicConfig(logging.DEBUG)
assert(rootCfg.level == logging.DEBUG)
assert(rootCfg.handlers().len == handlerCount)

# New positional order: level, fmt, style, filename, filemode, stream.
logging.basicConfig(logging.INFO, "%(levelname)s %(message)s", void, void, void, "stdout")
assert(rootCfg.level == logging.INFO)
assert(rootCfg.handlers().len == 1)

# Keyword form.
logging.basicConfig(level=logging.WARNING, fmt="%(message)s", stream="stderr")
assert(rootCfg.level == logging.WARNING)
assert(rootCfg.handlers().len == 1)

# filename and stream are mutually exclusive.
mutex = false
try {
  logging.basicConfig(logging.INFO, void, void, "/tmp/spec_logging_mutex.log", "a", "stdout")
} catch e : ValueError {
  mutex = true
}
assert(mutex, "filename + stream must raise ValueError")

# ============================================================
# all PASS
# ============================================================
<: "PASS: logging SPEC tests\n"
