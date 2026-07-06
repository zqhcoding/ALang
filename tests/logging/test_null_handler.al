#!al
import logging

record = {
    "name": "n", "level": 50, "levelname": "CRITICAL",
    "message": "null test", "created": 0.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}

nullH = logging.NullHandler()
nullH.setLevel(logging.DEBUG)
nullH.handle(record)

nullH.setLevel(logging.ERROR)
lowRecord = record
lowRecord["level"] = 20
lowRecord["levelname"] = "INFO"
nullH.handle(lowRecord)

<: "PASS: null handler tests\n"
