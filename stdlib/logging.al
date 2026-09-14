# ALang logging module
#
# Usage:
#   import logging
#   logging.basicConfig(level=logging.DEBUG)
#   logging.info("hello world")
#   logger = logging.getLogger("myapp")
#   logger.warning("test")

import time
import fs
import http
import socket
import sys
import os

# ============================================================
# Level Constants
# ============================================================
NOTSET = 0
DEBUG = 10
INFO = 20
WARNING = 30
ERROR = 40
CRITICAL = 50

# ============================================================
# Level Name Helpers
# ============================================================
_levelToName = {}

function _initLevelNames() {
    if !_levelToName.empty() { return }
    _levelToName[NOTSET] = "NOTSET"
    _levelToName[DEBUG] = "DEBUG"
    _levelToName[INFO] = "INFO"
    _levelToName[WARNING] = "WARNING"
    _levelToName[ERROR] = "ERROR"
    _levelToName[CRITICAL] = "CRITICAL"
}

function _resolveLevel(level) {
    if type(level).name != "str" {
        return level
    }
    if level == "NOTSET" { return NOTSET }
    if level == "DEBUG" { return DEBUG }
    if level == "INFO" { return INFO }
    if level == "WARNING" { return WARNING }
    if level == "ERROR" { return ERROR }
    if level == "CRITICAL" { return CRITICAL }
    return level
}

function getLevelName(level) {
    _initLevelNames()
    name = _levelToName.get(level)
    if name == void {
        return %"Level {level}"
    }
    return name
}

function addLevelName(level, name) {
    _initLevelNames()
    _levelToName[level] = name
}

# ============================================================
# Internal Classes
# ============================================================

# ---------- Formatter ----------
class _Formatter {
    _fmt = ""
    _datefmt = "%Y-%m-%d %H:%M:%S"
    _style = "%"

    method set(fmt, datefmt, style) {
        if fmt != void { _fmt = fmt }
        if datefmt != void { _datefmt = datefmt }
        if style != void { _style = style }
        return this
    }

    method usesTime() {
        if _style == "%" {
            return _fmt.contains("%(asctime)")
        }
        if _style == "{" {
            return _fmt.contains("{asctime}")
        }
        if _style == "$" {
            return _fmt.contains("$asctime") || _fmt.contains("${asctime}")
        }
        return false
    }

    method format(record) {
        if usesTime() {
            record["asctime"] = time.strftime(_datefmt, record["created"])
        }
        msg = _fmt
        # pid/tid/coroid are stamped into every record produced by the logger,
        # but format() also accepts hand-built records (tests, user code);
        # read them tolerantly so a minimal record still formats.
        if _style == "%" {
            msg = msg.replace("%(name)s", record["name"])
            msg = msg.replace("%(levelname)s", record["levelname"])
            msg = msg.replace("%(message)s", record["message"])
            msg = msg.replace("%(asctime)s", record["asctime"])
            msg = msg.replace("%(funcName)s", record["funcName"])
            msg = msg.replace("%(pathname)s", record["pathname"])
            msg = msg.replace("%(filename)s", record["filename"])
            msg = msg.replace("%(lineno)d", str(record["lineno"]))
            msg = msg.replace("%(levelno)d", str(record["level"]))
            msg = msg.replace("%(pid)d", str(record.get("pid", 0)))
            msg = msg.replace("%(tid)d", str(record.get("tid", 0)))
            msg = msg.replace("%(coroid)d", str(record.get("coroid", 0)))
        } elif _style == "{" {
            msg = msg.replace("{name}", record["name"])
            msg = msg.replace("{levelname}", record["levelname"])
            msg = msg.replace("{message}", record["message"])
            msg = msg.replace("{asctime}", record["asctime"])
            msg = msg.replace("{funcName}", record["funcName"])
            msg = msg.replace("{pathname}", record["pathname"])
            msg = msg.replace("{filename}", record["filename"])
            msg = msg.replace("{lineno}", str(record["lineno"]))
            msg = msg.replace("{levelno}", str(record["level"]))
            msg = msg.replace("{pid}", str(record.get("pid", 0)))
            msg = msg.replace("{tid}", str(record.get("tid", 0)))
            msg = msg.replace("{coroid}", str(record.get("coroid", 0)))
        } elif _style == "$" {
            msg = msg.replace("$name", record["name"])
            msg = msg.replace("$levelname", record["levelname"])
            msg = msg.replace("$message", record["message"])
            msg = msg.replace("$asctime", record["asctime"])
            msg = msg.replace("$funcName", record["funcName"])
            msg = msg.replace("$pathname", record["pathname"])
            msg = msg.replace("$filename", record["filename"])
            msg = msg.replace("$lineno", str(record["lineno"]))
            msg = msg.replace("$levelno", str(record["level"]))
            msg = msg.replace("${name}", record["name"])
            msg = msg.replace("${levelname}", record["levelname"])
            msg = msg.replace("${message}", record["message"])
            msg = msg.replace("${asctime}", record["asctime"])
            msg = msg.replace("${funcName}", record["funcName"])
            msg = msg.replace("${pathname}", record["pathname"])
            msg = msg.replace("${filename}", record["filename"])
            msg = msg.replace("${lineno}", str(record["lineno"]))
            msg = msg.replace("${levelno}", str(record["level"]))
        }
        return msg
    }
}

# ---------- Handler (base) ----------
class _Handler {
    _level = NOTSET
    _formatter = void

    method setLevel(level) {
        _level = _resolveLevel(level)
    }

    method setFormatter(formatter) {
        _formatter = formatter
    }

    method format(record) {
        if _formatter != void {
            return _formatter.format(record)
        }
        # Omit the "[name] " prefix when the logger name is empty - a bare
        # "ERROR: message" reads better than "[] ERROR: message".
        name = record["name"]
        if name == void || name.len == 0 {
            return record["levelname"] + ": " + record["message"]
        }
        return "[" + name + "] " + record["levelname"] + ": " + record["message"]
    }

    method handle(record) {
        if record["level"] >= _level {
            # Use this.format explicitly: a bare format(record) would resolve to
            # the global format(x, spec) intrinsic (SPEC 18.6), not this method.
            record["formatted"] = this.format(record)
            emit(record)
        }
    }

    method emit(record) {
    }

    method close() {
    }
}

# ---------- StreamHandler ----------
class _StreamHandler(_Handler) {
    method emit(record) {
        <: record["formatted"] + "\n"
    }
}

# ---------- FileHandler ----------
class _FileHandler(_Handler) {
    _filename = ""
    _mode = "a"
    _file = void

    method config(filename, mode) {
        if filename != void { _filename = filename }
        if mode != void { _mode = mode }
        return this
    }

    method _ensureOpen() {
        if _file == void {
            _file = fs.open(_filename, _mode)
        }
    }

    method emit(record) {
        _ensureOpen()
        if _file != void {
            _file.write(record["formatted"] + "\n")
        }
    }

    method close() {
        if _file != void {
            _file.close()
            _file = void
        }
    }
}

# ---------- NullHandler ----------
class _NullHandler(_Handler) {
    method emit(record) {
    }
}

# ---------- RotatingFileHandler ----------
class _RotatingFileHandler(_FileHandler) {
    _maxBytes = 0
    _backupCount = 0
    _currentSize = 0

    method config(filename, mode, maxBytes, backupCount) {
        if filename != void { _filename = filename }
        if mode != void { _mode = mode }
        if maxBytes != void { _maxBytes = maxBytes }
        if backupCount != void { _backupCount = backupCount }
        _currentSize = 0
        return this
    }

    method doRollover() {
        if _backupCount > 0 {
            lastName = _filename + "." + str(_backupCount)
            if fs.exists(lastName) {
                fs.removeFile(lastName)
            }
            i = _backupCount - 1
            while i >= 1 {
                oldName = _filename + "." + str(i)
                newName = _filename + "." + str(i + 1)
                if fs.exists(oldName) {
                    fs.rename(oldName, newName)
                }
                i = i - 1
            }
            if fs.exists(_filename) {
                close()
                fs.rename(_filename, _filename + ".1")
            }
        }
    }

    method emit(record) {
        if _maxBytes > 0 {
            _ensureOpen()
            if _file != void {
                if _currentSize >= _maxBytes {
                    doRollover()
                    _file = void
                    _currentSize = 0
                }
            }
        }
        _ensureOpen()
        if _file != void {
            line = record["formatted"] + "\n"
            _file.write(line)
            _currentSize = _currentSize + line.len
        }
    }
}

# ---------- TimedRotatingFileHandler ----------
class _TimedRotatingFileHandler(_FileHandler) {
    _when = "d"
    _interval = 1
    _backupCount = 0
    _utc = false
    _lastRollover = 0

    method config(filename, when, interval, backupCount, utc) {
        if filename != void { _filename = filename }
        if when != void { _when = when }
        if interval != void { _interval = interval }
        if backupCount != void { _backupCount = backupCount }
        if utc != void { _utc = utc }
        _lastRollover = time.time()
        return this
    }

    method _intervalSeconds(when) {
        if when == "s" { return 1 }
        if when == "m" { return 60 }
        if when == "h" { return 3600 }
        if when == "d" { return 86400 }
        if when == "w" { return 604800 }
        if when == "midnight" { return 86400 }
        return 86400
    }

    method doRollover() {
        if _file != void {
            _file.close()
            _file = void
        }
        suffix = time.strftime("%Y%m%d_%H%M%S", _lastRollover)
        if fs.exists(_filename) {
            fs.rename(_filename, _filename + "." + suffix)
        }
        _lastRollover = time.time()
    }

    method emit(record) {
        _ensureOpen()
        if _file == void { return }
        now = time.time()
        elapsed = now - _lastRollover
        interval = _interval * _intervalSeconds(_when)
        if elapsed >= interval {
            doRollover()
            _ensureOpen()
            if _file == void { return }
        }
        _file.write(record["formatted"] + "\n")
    }
}

# ---------- HTTPHandler ----------
class _HTTPHandler(_Handler) {
    _url = ""
    _method = "POST"

    method config(url, httpMethod) {
        if url != void { _url = url }
        if httpMethod != void { _method = httpMethod }
        return this
    }

    method emit(record) {
        headers = {"Content-Type": "text/plain"}
        http.post(_url, record["formatted"], headers)
    }
}

# ---------- SocketHandler ----------
class _SocketHandler(_Handler) {
    _host = ""
    _port = 0

    method config(host, port) {
        if host != void { _host = host }
        if port != void { _port = port }
        return this
    }

    method emit(record) {
        sock = socket.tcpConnect(_host, _port)
        if sock != void {
            socket.tcpSend(sock, record["formatted"] + "\n")
            socket.tcpClose(sock)
        }
    }
}

# ---------- Logger ----------
class _Logger {
    name = ""
    level = NOTSET
    parent = void
    _handlers = []
    propagate = true
    disabled = false

    method setLevel(level) {
        this.level = _resolveLevel(level)
    }

    method getEffectiveLevel() {
        logger = this
        while logger.level == NOTSET {
            if logger.parent == void { break }
            logger = logger.parent
        }
        if logger.level == NOTSET {
            return WARNING
        }
        return logger.level
    }

    method isEnabledFor(level) {
        if disabled { return false }
        return level >= getEffectiveLevel()
    }

    method addHandler(handler) {
        _handlers.append(handler)
    }

    method removeHandler(handler) {
        _handlers.remove(handler)
    }

    method clearHandlers() {
        _handlers.clear()
    }

    method handlers() {
        return _handlers
    }

    method callHandlers(record) {
        handled = callHandlersRec(record)
        if !handled && lastResort != void {
            if isEnabledFor(WARNING) {
                lastResort.handle(record)
            }
        }
    }

    method callHandlersRec(record) {
        hadHandler = _handlers.len > 0
        i = 0
        while i < _handlers.len {
            _handlers[i].handle(record)
            i = i + 1
        }
        if propagate && parent != void {
            parentHandled = parent.callHandlersRec(record)
            if parentHandled { hadHandler = true }
        }
        return hadHandler
    }

    method makeRecord(level, msg) {
        return _makeRecord(level, msg, "", 0, "")
    }

    method _makeRecord(level, msg, pathname, lineno, codeName) {
        _initLevelNames()
        pn = pathname
        ln = lineno
        cn = codeName
        if pn == void { pn = "" }
        if ln == void { ln = 0 }
        if cn == void { cn = "" }
        fn = ""
        if pn.len > 0 {
            dot = pn.rfind("/")
            if dot >= 0 {
                fn = pn.slice(dot + 1, pn.len)
            } else {
                fn = pn
            }
        }
        return {
            "name": name,
            "level": level,
            "levelname": _levelToName.get(level, str("Level ") + str(level)),
            "message": msg,
            "created": time.time(),
            "asctime": "",
            "funcName": cn,
            "lineno": ln,
            "pathname": pn,
            "filename": fn,
            "pid": os.pid(),
            "tid": sys.tid(),
            "coroid": sys.coroId()
        }
    }

    method log(level, msg, pathname = "", lineno = 0, codeName = "") {
        if disabled { return }
        if !isEnabledFor(level) { return }
        record = _makeRecord(level, msg, pathname, lineno, codeName)
        callHandlers(record)
    }

    method debug(msg) {
        loc = sys.frame(1)
        log(DEBUG, msg, loc["filename"], loc["lineno"], loc["codeName"])
    }
    method info(msg) {
        loc = sys.frame(1)
        log(INFO, msg, loc["filename"], loc["lineno"], loc["codeName"])
    }
    method warning(msg) {
        loc = sys.frame(1)
        log(WARNING, msg, loc["filename"], loc["lineno"], loc["codeName"])
    }
    method error(msg) {
        loc = sys.frame(1)
        log(ERROR, msg, loc["filename"], loc["lineno"], loc["codeName"])
    }
    method critical(msg) {
        loc = sys.frame(1)
        log(CRITICAL, msg, loc["filename"], loc["lineno"], loc["codeName"])
    }
}

# ============================================================
# Factory Functions (public API)
# ============================================================

function Formatter() {
    return _Formatter()
}

function StreamHandler() {
    return _StreamHandler()
}

function FileHandler() {
    return _FileHandler()
}

function NullHandler() {
    return _NullHandler()
}

function RotatingFileHandler() {
    return _RotatingFileHandler()
}

function TimedRotatingFileHandler() {
    return _TimedRotatingFileHandler()
}

function HTTPHandler() {
    return _HTTPHandler()
}

function SocketHandler() {
    return _SocketHandler()
}

# ============================================================
# Module State & Logger Registry
# ============================================================
_loggers = {}

function getLogger(name) {
    if name == void { name = "" }
    if _loggers.contains(name) {
        return _loggers[name]
    }
    if name == "" {
        root = _Logger(name="", level=WARNING)
        root.addHandler(StreamHandler())
        _loggers.put("", root)
        return root
    }
    dotPos = name.rfind(".")
    if dotPos >= 0 {
        parentName = name.slice(0, dotPos)
        parent = getLogger(parentName)
    } else {
        parent = getLogger("")
    }
    logger = _Logger(name=name, level=NOTSET, parent=parent)
    _loggers.put(name, logger)
    return logger
}

# ============================================================
# basicConfig - configure the root logger
# ============================================================
function basicConfig(level, fmt, filename, filemode, style) {
    root = getLogger("")
    if level != void {
        root.setLevel(_resolveLevel(level))
    }
    root.clearHandlers()
    handler = void
    if filename != void {
        if filemode == void { filemode = "a" }
        handler = FileHandler()
        handler.config(filename, filemode)
    } else {
        handler = StreamHandler()
    }
    if fmt != void {
        if style == void { style = "%" }
        formatter = Formatter()
        formatter.set(fmt, void, style)
        handler.setFormatter(formatter)
    }
    root.addHandler(handler)
}

# ============================================================
# Root Convenience Functions
# ============================================================
function debug(msg) {
    loc = sys.frame(1)
    getLogger("").log(DEBUG, msg, loc["filename"], loc["lineno"], loc["codeName"])
}
function info(msg) {
    loc = sys.frame(1)
    getLogger("").log(INFO, msg, loc["filename"], loc["lineno"], loc["codeName"])
}
function warning(msg) {
    loc = sys.frame(1)
    getLogger("").log(WARNING, msg, loc["filename"], loc["lineno"], loc["codeName"])
}
function error(msg) {
    loc = sys.frame(1)
    getLogger("").log(ERROR, msg, loc["filename"], loc["lineno"], loc["codeName"])
}
function critical(msg) {
    loc = sys.frame(1)
    getLogger("").log(CRITICAL, msg, loc["filename"], loc["lineno"], loc["codeName"])
}

# Legacy compatibility
function levelName(level) { return getLevelName(level) }
function formatMessage(name, level, message) {
    return "[" + name + "] " + getLevelName(level) + ": " + message
}

# ============================================================
# shutdown and lastResort
# ============================================================

# Fallback handler used when a logger has no handlers configured.
# Mirrors Python's logging.lastResort: a StreamHandler writing to stderr
# at WARNING level.
class _LastResort(_StreamHandler) {
}

lastResort = _LastResort()
lastResort.setLevel(WARNING)

# Close all handlers attached to all known loggers. Idempotent.
# Iterates the logger registry and calls .close() on every handler; safe
# to call multiple times (subsequent calls are no-ops on already-closed
# handlers).
function shutdown() {
    for name : _loggers.keys() {
        lg = _loggers[name]
        if lg != void {
            for h : lg.handlers() {
                if h != void {
                    h.close()
                }
            }
        }
    }
}
