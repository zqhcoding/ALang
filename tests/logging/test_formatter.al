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

# ---------- $ style: pid/tid/coroid (bare and braced forms) ----------
recFull = {
    "name": "test", "level": 30, "levelname": "WARNING",
    "message": "hello", "created": 1000000.0, "asctime": "",
    "funcName": "myFunc", "lineno": 42, "pathname": "/path/to/file.al", "filename": "file.al",
    "pid": 4321, "tid": 7, "coroid": 9
}

fmt14 = logging.Formatter()
fmt14.set("$pid $tid $coroid", void, "$")
assert(fmt14.format(recFull) == "4321 7 9")

fmt15 = logging.Formatter()
fmt15.set("${pid} ${tid} ${coroid}", void, "$")
assert(fmt15.format(recFull) == "4321 7 9")

fmt16 = logging.Formatter()
fmt16.set("%(pid)d %(tid)d %(coroid)d", void, "%")
assert(fmt16.format(recFull) == "4321 7 9")

fmt17 = logging.Formatter()
fmt17.set("{pid} {tid} {coroid}", void, "{")
assert(fmt17.format(recFull) == "4321 7 9")

# Bare and braced $ forms mix freely; other styles' tokens stay literal.
fmt18 = logging.Formatter()
fmt18.set("$pid/${pid} {pid} %(pid)d", void, "$")
assert(fmt18.format(recFull) == "4321/4321 {pid} %(pid)d")

# Records without pid/tid/coroid format as 0 for every style.
fmt19 = logging.Formatter()
fmt19.set("$pid|$tid|$coroid", void, "$")
assert(fmt19.format(record) == "0|0|0")
fmt20 = logging.Formatter()
fmt20.set("{pid}|{tid}|{coroid}", void, "{")
assert(fmt20.format(record) == "0|0|0")
fmt21 = logging.Formatter()
fmt21.set("%(pid)d|%(tid)d|%(coroid)d", void, "%")
assert(fmt21.format(record) == "0|0|0")

# ---------- minimal hand-built records format without missing-key errors ----------
minimal = {"message": "hi"}
fmt22 = logging.Formatter()
fmt22.set("%(levelname)s: %(message)s", void, "%")
assert(fmt22.format(minimal) == ": hi")
fmt23 = logging.Formatter()
fmt23.set("{levelname}: {message}", void, "{")
assert(fmt23.format(minimal) == ": hi")
fmt24 = logging.Formatter()
fmt24.set("$levelname: $message", void, "$")
assert(fmt24.format(minimal) == ": hi")

# Missing created with asctime in the fmt falls back to time.time().
fmt25 = logging.Formatter()
fmt25.set("%(asctime)s %(message)s", "%Y", "%")
noCreated = {"message": "hi"}
out25 = fmt25.format(noCreated)
assert(out25.endsWith(" hi"), "asctime prefix then message, got: " + out25)
assert(!out25.contains("asctime"), "token must be substituted, got: " + out25)
assert(noCreated.contains("asctime"), "asctime should be stamped onto the record")
fmt26 = logging.Formatter()
fmt26.set("$asctime $message", "%Y", "$")
out26 = fmt26.format({"message": "hi"})
assert(out26.endsWith(" hi"), "$ asctime formats, got: " + out26)

# ---------- substitution values are never re-scanned ----------
# Token-like text inside the message stays literal, whatever style it mimics.
injRec = {
    "name": "test", "level": 30, "levelname": "WARNING",
    "message": "fake %(lineno)d and $pid and {tid} here", "created": 1000000.0,
    "asctime": "", "funcName": "f", "lineno": 1, "pathname": "p", "filename": "f"
}
fmt27 = logging.Formatter()
fmt27.set("%(levelname)s: %(message)s", void, "%")
assert(fmt27.format(injRec) == "WARNING: fake %(lineno)d and $pid and {tid} here")
fmt28 = logging.Formatter()
fmt28.set("m=$message", void, "$")
assert(fmt28.format(injRec) == "m=fake %(lineno)d and $pid and {tid} here")
fmt29 = logging.Formatter()
fmt29.set("m={message}", void, "{")
assert(fmt29.format(injRec) == "m=fake %(lineno)d and $pid and {tid} here")

# ---------- style escapes ----------
fmt30 = logging.Formatter()
fmt30.set("100%% sure %(message)s", void, "%")
assert(fmt30.format(record) == "100% sure hello")
fmt31 = logging.Formatter()
fmt31.set("%%(name)s", void, "%")
assert(fmt31.format(record) == "%(name)s")
fmt32 = logging.Formatter()
fmt32.set("{{name}} is not {message}", void, "{")
assert(fmt32.format(record) == "{name} is not hello")
fmt33 = logging.Formatter()
fmt33.set("$$pid is literal, $pid is not", void, "$")
assert(fmt33.format(recFull) == "$pid is literal, 4321 is not")

# ---------- repeated and adjacent tokens ----------
fmt34 = logging.Formatter()
fmt34.set("%(message)s|%(message)s", void, "%")
assert(fmt34.format(record) == "hello|hello")
fmt35 = logging.Formatter()
fmt35.set("$message|$message", void, "$")
assert(fmt35.format(record) == "hello|hello")
fmt36 = logging.Formatter()
fmt36.set("%(levelname)s%(message)s", void, "%")
assert(fmt36.format(record) == "WARNINGhello")
# No token is a prefix of another: adjacent levelname/name, levelno/lineno.
fmt37 = logging.Formatter()
fmt37.set("$levelname$name $levelno/$lineno", void, "$")
assert(fmt37.format(record) == "WARNINGtest 30/42")
fmt38 = logging.Formatter()
fmt38.set("{levelno}/{lineno}", void, "{")
assert(fmt38.format(record) == "30/42")

# ---------- unknown tokens stay literal ----------
fmt39 = logging.Formatter()
fmt39.set("%(bogus)s", void, "%")
assert(fmt39.format(record) == "%(bogus)s")
fmt40 = logging.Formatter()
fmt40.set("$bogus", void, "$")
assert(fmt40.format(record) == "$bogus")
fmt41 = logging.Formatter()
fmt41.set("{bogus}", void, "{")
assert(fmt41.format(record) == "{bogus}")

# ---------- empty format string ----------
fmt42 = logging.Formatter()
fmt42.set("", void, "%")
assert(fmt42.format(record) == "")

# ---------- unicode text around tokens ----------
uRec = {
    "name": "测试", "level": 20, "levelname": "INFO",
    "message": "你好", "created": 1000000.0, "asctime": "",
    "funcName": "f", "lineno": 1, "pathname": "p", "filename": "f"
}
fmt43 = logging.Formatter()
fmt43.set("日志:%(message)s!", void, "%")
assert(fmt43.format(uRec) == "日志:你好!")
fmt44 = logging.Formatter()
fmt44.set("$levelname:$message", void, "$")
assert(fmt44.format(uRec) == "INFO:你好")

<: "PASS: formatter tests\n"
