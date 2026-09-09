#!al
import logging

record = {
    "name": "test", "level": 30, "levelname": "WARNING",
    "message": "hello", "created": 1000000.0, "asctime": "",
    "funcName": "myFunc", "lineno": 42, "pathname": "/path/to/file.al", "filename": "file.al"
}

fmt1 = logging.Formatter()
fmt1.set("%(levelname)s: %(message)s", "%H:%M:%S", "%")
assert(fmt1.format(record) == "WARNING: hello")

fmt2 = logging.Formatter()
fmt2.set("%(name)s %(levelname)s %(message)s %(funcName)s %(filename)s %(lineno)d %(levelno)d", void, "%")
r2 = fmt2.format(record)
assert(r2.contains("test"))
assert(r2.contains("WARNING"))
assert(r2.contains("hello"))
assert(r2.contains("myFunc"))
assert(r2.contains("file.al"))
assert(r2.contains("42"))
assert(r2.contains("30"))

fmt3 = logging.Formatter()
fmt3.set("{levelname}: {message}", void, "{")
assert(fmt3.format(record) == "WARNING: hello")

fmt4 = logging.Formatter()
fmt4.set("{name} {funcName} {filename} {lineno} {levelno}", void, "{")
r4 = fmt4.format(record)
assert(r4.contains("test"))
assert(r4.contains("myFunc"))
assert(r4.contains("42"))

fmt5 = logging.Formatter()
fmt5.set("$levelname: $message", void, "$")
assert(fmt5.format(record) == "WARNING: hello")

fmt6 = logging.Formatter()
fmt6.set("${levelname}: ${message}", void, "$")
assert(fmt6.format(record) == "WARNING: hello")

fmt7 = logging.Formatter()
fmt7.set("$name $funcName $filename $lineno $levelno", void, "$")
r7 = fmt7.format(record)
assert(r7.contains("test"))
assert(r7.contains("myFunc"))
assert(r7.contains("42"))

assert(fmt1.usesTime() == false)
fmt8 = logging.Formatter()
fmt8.set("%(asctime)s %(message)s", void, "%")
assert(fmt8.usesTime() == true)

fmt9 = logging.Formatter()
fmt9.set("{asctime} {message}", void, "{")
assert(fmt9.usesTime() == true)
fmt10 = logging.Formatter()
fmt10.set("{message}", void, "{")
assert(fmt10.usesTime() == false)

fmt11 = logging.Formatter()
fmt11.set("$asctime $message", void, "$")
assert(fmt11.usesTime() == true)
fmt12 = logging.Formatter()
fmt12.set("${asctime} ${message}", void, "$")
assert(fmt12.usesTime() == true)
fmt13 = logging.Formatter()
fmt13.set("$message", void, "$")
assert(fmt13.usesTime() == false)

fmt8.format(record)
assert(record["asctime"] != "")

h = logging.StreamHandler()
assert(h.format(record) == "[test] WARNING: hello")

# Empty logger name: the "[name] " prefix is omitted entirely (a bare
# "ERROR: msg" reads better than "[] ERROR: msg").
anonRecord = {
    "name": "", "level": 40, "levelname": "ERROR",
    "message": "boom", "created": 1000000.0, "asctime": "",
    "funcName": "", "lineno": 0, "pathname": "", "filename": ""
}
assert(h.format(anonRecord) == "ERROR: boom")

<: "PASS: formatter tests\n"
