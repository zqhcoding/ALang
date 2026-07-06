#!al
import logging

record = {
    "name": "t", "level": 30, "levelname": "WARNING",
    "message": "hello", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

handler = logging.StreamHandler()
assert(handler.format(record) == "[t] WARNING: hello")

fmt = logging.Formatter()
fmt.set("%(message)s", void, "%")
handler.setFormatter(fmt)
assert(handler.format(record) == "hello")

handler.setLevel(logging.ERROR)
handler.handle(record)
record["level"] = 40
record["levelname"] = "ERROR"
record["message"] = "error msg"
handler.handle(record)

<: "PASS: stream handler tests\n"
