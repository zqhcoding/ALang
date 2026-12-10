#!al
import logging
import fs
import sys
import os

TMP = void

if sys.platform == "windows" {
    TMP = os.getEnv("TEMP") + "/"
} else {
    TMP = "/tmp/"
}

record = {
    "name": "x", "level": 20, "levelname": "INFO",
    "message": "file test data", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

fmt = logging.Formatter()
fmt.set("%(message)s", void, "%")

fh = logging.FileHandler()
fh.config(TMP + "test_fh_write.log", "w")
fh.setLevel(logging.DEBUG)
fh.setFormatter(fmt)
fh.handle(record)
fh.close()
content = fs.readFile(TMP + "test_fh_write.log")
assert(content.contains("file test data"))

fh2 = logging.FileHandler()
fh2.config(TMP + "test_fh_append.log", "w")
fh2.setFormatter(fmt)
rec1 = record
rec1["message"] = "first"
fh2.handle(rec1)
fh2.close()

fh3 = logging.FileHandler()
fh3.config(TMP + "test_fh_append.log", "a")
fh3.setFormatter(fmt)
rec2 = record
rec2["message"] = "second"
fh3.handle(rec2)
fh3.close()
content2 = fs.readFile(TMP + "test_fh_append.log")
assert(content2.contains("first"))
assert(content2.contains("second"))

fh4 = logging.FileHandler()
fh4.config(TMP + "test_fh_filter.log", "w")
fh4.setLevel(logging.ERROR)
fh4.setFormatter(fmt)
rec3 = record
rec3["message"] = "should not appear"
fh4.handle(rec3)
rec4 = record
rec4["level"] = 40
rec4["levelname"] = "ERROR"
rec4["message"] = "error msg"
fh4.handle(rec4)
fh4.close()
content3 = fs.readFile(TMP + "test_fh_filter.log")
assert(!content3.contains("should not appear"))
assert(content3.contains("error msg"))

<: "PASS: file handler tests\n"
