#!al
import logging
import fs
import time

record = {
    "name": "t", "level": 20, "levelname": "INFO",
    "message": "timed test data", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

fmt = logging.Formatter()
fmt.set("%(message)s", void, "%")

tfh = logging.TimedRotatingFileHandler()
tfh.config("/tmp/test_timed_sec.log", "s", 1, 3, false)
tfh.setLevel(logging.DEBUG)
tfh.setFormatter(fmt)

tfh.handle(record)
time.sleep(1.5)
tfh.handle(record)
tfh.close()
assert(fs.exists("/tmp/test_timed_sec.log"))

<: "PASS: timed rotating handler tests\n"
