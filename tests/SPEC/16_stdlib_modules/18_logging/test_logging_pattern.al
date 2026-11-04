#!al
# SPEC test for the logging module FileHandler filename pattern support
# (spec 12.4.1). The configured filename is an strftime pattern: the active file name is the
# pattern expanded to the current local time, and the handler reopens a new
# file whenever the expansion changes (lazy, on the first emit after the
# change; the previous file is left in place). Names without directives pass
# through unchanged, and a literal % must be written as %%.

import logging
import fs
import time

# Clean artifacts from previous runs so stale files cannot satisfy asserts.
for e : fs.listDir("/tmp") {
    if e.startsWith("spec_pat_") {
        fs.removeFile("/tmp/" + e)
    }
}

# ============================================================
# plain filename passes through unchanged (basicConfig path)
# ============================================================
plainPath = "/tmp/spec_pat_plain.log"
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s %(message)s", filename=plainPath, filemode="w")
logging.info("plain-one")
logging.info("plain-two")
assert(fs.exists(plainPath))
plainContent = fs.readFile(plainPath)
assert(plainContent.contains("plain-one"))
assert(plainContent.contains("plain-two"))

# ============================================================
# date expansion: active name is the pattern expanded to now
# ============================================================
dayPattern = "/tmp/spec_pat_day_%Y%m%d.log"
expectedDay = "/tmp/spec_pat_day_" + time.strftime("%Y%m%d", time.time()) + ".log"
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s %(message)s", filename=dayPattern, filemode="w")
logging.info("day-one")
assert(fs.exists(expectedDay))
assert(!fs.exists(dayPattern))
assert(fs.readFile(expectedDay).contains("day-one"))

# same-day reuse: a second write lands in the same file
time.sleep(0.1)
logging.info("day-two")
dayContent = fs.readFile(expectedDay)
assert(dayContent.contains("day-one"))
assert(dayContent.contains("day-two"))

# ============================================================
# expansion change reopens a new file and keeps the old one
# ============================================================
secPattern = "/tmp/spec_pat_switch_%H%M%S.log"
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s %(message)s", filename=secPattern, filemode="w")
logging.info("switch-one")
first = ""
for e : fs.listDir("/tmp") {
    if e.startsWith("spec_pat_switch_") {
        first = e
        break
    }
}
assert(first != "")
assert(fs.readFile("/tmp/" + first).contains("switch-one"))
time.sleep(1.3)
logging.info("switch-two")
second = ""
for e : fs.listDir("/tmp") {
    if e.startsWith("spec_pat_switch_") && e != first {
        second = e
        break
    }
}
assert(second != "")
assert(fs.readFile("/tmp/" + first).contains("switch-one"))
assert(!fs.readFile("/tmp/" + first).contains("switch-two"))
assert(fs.readFile("/tmp/" + second).contains("switch-two"))

# ============================================================
# literal %% escape in the pattern
# ============================================================
escPattern = "/tmp/spec_pat_esc_%%pct_%Y%m%d.log"
expectedEsc = "/tmp/spec_pat_esc_%pct_" + time.strftime("%Y%m%d", time.time()) + ".log"
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s %(message)s", filename=escPattern, filemode="w")
logging.info("esc-one")
assert(fs.exists(expectedEsc))
assert(fs.readFile(expectedEsc).contains("esc-one"))

# ============================================================
# factory path: FileHandler + config + named logger
# ============================================================
facPattern = "/tmp/spec_pat_fac_%Y%m%d.log"
expectedFac = "/tmp/spec_pat_fac_" + time.strftime("%Y%m%d", time.time()) + ".log"
fh = logging.FileHandler()
fh.config(facPattern, "w")
fmt = logging.Formatter()
fmt.set("%(levelname)s %(message)s", void, "%")
fh.setFormatter(fmt)
facLogger = logging.getLogger("pattern_fac")
facLogger.setLevel(logging.DEBUG)
facLogger.propagate = false
facLogger.addHandler(fh)
facLogger.info("fac-one")
assert(fs.exists(expectedFac))
assert(fs.readFile(expectedFac).contains("fac-one"))

# ============================================================
# RotatingFileHandler composes with date patterns: rollover renames the
# expanded active name and writes continue into the fresh expansion
# ============================================================
rotPattern = "/tmp/spec_pat_rot_%Y%m%d.log"
expectedRot = "/tmp/spec_pat_rot_" + time.strftime("%Y%m%d", time.time()) + ".log"
rfh = logging.RotatingFileHandler()
rfh.config(rotPattern, "w", 40, 3)
rfh.setFormatter(fmt)
rotLogger = logging.getLogger("pattern_rot")
rotLogger.setLevel(logging.DEBUG)
rotLogger.propagate = false
rotLogger.addHandler(rfh)
rotLogger.info("rot-line-1-aaaaaaaaaa")
rotLogger.info("rot-line-2-bbbbbbbbbb")
rotLogger.info("rot-line-3-cccccccccc")
assert(fs.exists(expectedRot + ".1"))
assert(fs.readFile(expectedRot + ".1").contains("rot-line-1"))
rotLogger.info("rot-line-4-dddddddddd")
assert(fs.readFile(expectedRot).contains("rot-line-4"))

logging.shutdown()
<: "PASS: logging filename pattern SPEC tests\n"
