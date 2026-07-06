#!al
import logging
import fs

record = {
    "name": "r", "level": 20, "levelname": "INFO",
    "message": "data", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

fmt = logging.Formatter()
fmt.set("%(message)s", void, "%")

rfh = logging.RotatingFileHandler()
rfh.config("/tmp/test_rotate_bytes.log", "w", 50, 3)
rfh.setLevel(logging.DEBUG)
rfh.setFormatter(fmt)

i = 0
while i < 30 {
    record["message"] = "line " + i + " " + "XXXXX"
    rfh.handle(record)
    i = i + 1
}
rfh.close()

assert(fs.exists("/tmp/test_rotate_bytes.log"))
rot1 = fs.exists("/tmp/test_rotate_bytes.log.1")
rot2 = fs.exists("/tmp/test_rotate_bytes.log.2")
assert(rot1 == true)

rfh2 = logging.RotatingFileHandler()
rfh2.config("/tmp/test_rotate_noroll.log", "w", 0, 3)
rfh2.setLevel(logging.DEBUG)
rfh2.setFormatter(fmt)
rfh2.handle(record)
rfh2.close()
assert(fs.exists("/tmp/test_rotate_noroll.log"))

<: "PASS: rotating handler tests\n"
