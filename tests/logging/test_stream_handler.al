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
# level 30 (WARNING) < handler level 40 (ERROR): filtered, no formatting.
handler.handle(record)
assert(record.get("formatted") == void, "filtered record must not be formatted")

record["level"] = 40
record["levelname"] = "ERROR"
record["message"] = "error msg"
# Regression (SPEC 18.6): a bare format(record) inside handle() used to resolve
# to the global format(x, spec) intrinsic, storing ToString(record) — the raw
# dict — in record["formatted"]. handle() must use this.format() and store the
# formatter's output ("error msg" from the %(message)s formatter).
handler.handle(record)
assert(record["formatted"] == "error msg",
       "handle() must store the formatted line, not the raw dict")

<: "PASS: stream handler tests\n"
