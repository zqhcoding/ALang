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

function getLevelName(level) {
    _initLevelNames()
    name = _levelToName.get(level)
    if name == void {
        return "Level " + level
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
        if fmt != void { this._fmt = fmt }
        if datefmt != void { this._datefmt = datefmt }
        if style != void { this._style = style }
        return this
    }

    method usesTime() {
        if this._style == "%" {
            return this._fmt.contains("%(asctime)")
        }
        if this._style == "{" {
            return this._fmt.contains("{asctime}")
        }
        if this._style == "$" {
            return this._fmt.contains("$asctime") || this._fmt.contains("${asctime}")
        }
        return false
    }

    method format(record) {
        if usesTime() {
            record["asctime"] = time.strftime(this._datefmt, record["created"])
        }
        msg = this._fmt
        if this._style == "%" {
            msg = msg.replace("%(name)s", record["name"])
            msg = msg.replace("%(levelname)s", record["levelname"])
            msg = msg.replace("%(message)s", record["message"])
            msg = msg.replace("%(asctime)s", record["asctime"])
            msg = msg.replace("%(funcName)s", record["funcName"])
            msg = msg.replace("%(pathname)s", record["pathname"])
            msg = msg.replace("%(filename)s", record["filename"])
            msg = msg.replace("%(lineno)d", "" + record["lineno"])
            msg = msg.replace("%(levelno)d", "" + record["level"])
        } elif this._style == "{" {
            msg = msg.replace("{name}", record["name"])
            msg = msg.replace("{levelname}", record["levelname"])
            msg = msg.replace("{message}", record["message"])
            msg = msg.replace("{asctime}", record["asctime"])
            msg = msg.replace("{funcName}", record["funcName"])
            msg = msg.replace("{pathname}", record["pathname"])
            msg = msg.replace("{filename}", record["filename"])
            msg = msg.replace("{lineno}", "" + record["lineno"])
            msg = msg.replace("{levelno}", "" + record["level"])
        } elif this._style == "$" {
            msg = msg.replace("$name", record["name"])
            msg = msg.replace("$levelname", record["levelname"])
            msg = msg.replace("$message", record["message"])
            msg = msg.replace("$asctime", record["asctime"])
            msg = msg.replace("$funcName", record["funcName"])
            msg = msg.replace("$pathname", record["pathname"])
            msg = msg.replace("$filename", record["filename"])
            msg = msg.replace("$lineno", "" + record["lineno"])
            msg = msg.replace("$levelno", "" + record["level"])
            msg = msg.replace("${name}", record["name"])
            msg = msg.replace("${levelname}", record["levelname"])
            msg = msg.replace("${message}", record["message"])
            msg = msg.replace("${asctime}", record["asctime"])
            msg = msg.replace("${funcName}", record["funcName"])
            msg = msg.replace("${pathname}", record["pathname"])
            msg = msg.replace("${filename}", record["filename"])
            msg = msg.replace("${lineno}", "" + record["lineno"])
            msg = msg.replace("${levelno}", "" + record["level"])
        }
        return msg
    }
}

# ---------- Handler (base) ----------
class _Handler {
    _level = NOTSET
    _formatter = void

    method setLevel(level) {
        this._level = level
    }

    method setFormatter(formatter) {
        this._formatter = formatter
    }

    method format(record) {
        if this._formatter != void {
            return this._formatter.format(record)
        }
        return "[" + record["name"] + "] " + record["levelname"] + ": " + record["message"]
    }

    method handle(record) {
        if record["level"] >= this._level {
            record["formatted"] = format(record)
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
        if filename != void { this._filename = filename }
        if mode != void { this._mode = mode }
        return this
    }

    method _ensureOpen() {
        if this._file == void {
            this._file = fs.open(this._filename, this._mode)
        }
    }

    method emit(record) {
        _ensureOpen()
        if this._file != void {
            this._file.write(record["formatted"] + "\n")
        }
    }

    method close() {
        if this._file != void {
            this._file.close()
            this._file = void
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

    method config(filename, mode, maxBytes, backupCount) {
        if filename != void { this._filename = filename }
        if mode != void { this._mode = mode }
        if maxBytes != void { this._maxBytes = maxBytes }
        if backupCount != void { this._backupCount = backupCount }
        return this
    }

    method doRollover() {
        if this._backupCount > 0 {
            lastName = this._filename + "." + this._backupCount
            if fs.exists(lastName) {
                fs.remove(lastName)
            }
            i = this._backupCount - 1
            while i >= 1 {
                oldName = this._filename + "." + i
                newName = this._filename + "." + (i + 1)
                if fs.exists(oldName) {
                    fs.rename(oldName, newName)
                }
                i = i - 1
            }
            if fs.exists(this._filename) {
                close()
                fs.rename(this._filename, this._filename + ".1")
            }
        }
    }

    method emit(record) {
        if this._maxBytes > 0 {
            _ensureOpen()
            if this._file != void {
                size = fs.size(this._filename)
                if size >= this._maxBytes {
                    doRollover()
                    this._file = void
                }
            }
        }
        _ensureOpen()
        if this._file != void {
            this._file.write(record["formatted"] + "\n")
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
        if filename != void { this._filename = filename }
        if when != void { this._when = when }
        if interval != void { this._interval = interval }
        if backupCount != void { this._backupCount = backupCount }
        if utc != void { this._utc = utc }
        this._lastRollover = time.time()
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
        if this._file != void {
            this._file.close()
            this._file = void
        }
        suffix = time.strftime("%Y%m%d_%H%M%S", this._lastRollover)
        if fs.exists(this._filename) {
            fs.rename(this._filename, this._filename + "." + suffix)
        }
        this._lastRollover = time.time()
    }

    method emit(record) {
        _ensureOpen()
        if this._file == void { return }
        now = time.time()
        elapsed = now - this._lastRollover
        interval = this._interval * _intervalSeconds(this._when)
        if elapsed >= interval {
            doRollover()
            _ensureOpen()
            if this._file == void { return }
        }
        this._file.write(record["formatted"] + "\n")
    }
}

# ---------- HTTPHandler ----------
class _HTTPHandler(_Handler) {
    _url = ""
    _method = "POST"

    method config(url, httpMethod) {
        if url != void { this._url = url }
        if httpMethod != void { this._method = httpMethod }
        return this
    }

    method emit(record) {
        headers = {"Content-Type": "text/plain"}
        http.post(this._url, record["formatted"], headers)
    }
}

# ---------- SocketHandler ----------
class _SocketHandler(_Handler) {
    _host = ""
    _port = 0

    method config(host, port) {
        if host != void { this._host = host }
        if port != void { this._port = port }
        return this
    }

    method emit(record) {
        sock = socket.tcpConnect(this._host, this._port)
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
        this.level = level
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
        if this.disabled { return false }
        return level >= getEffectiveLevel()
    }

    method addHandler(handler) {
        this._handlers.append(handler)
    }

    method removeHandler(handler) {
        this._handlers.remove(handler)
    }

    method clearHandlers() {
        this._handlers = []
    }

    method handlers() {
        return this._handlers
    }

    method callHandlers(record) {
        i = 0
        while i < this._handlers.len {
            this._handlers[i].handle(record)
            i = i + 1
        }
        if this.propagate && this.parent != void {
            this.parent.callHandlers(record)
        }
    }

    method makeRecord(level, msg) {
        _initLevelNames()
        return {
            "name": this.name,
            "level": level,
            "levelname": _levelToName.get(level, "Level " + level),
            "message": msg,
            "created": time.time(),
            "asctime": "",
            "funcName": "",
            "lineno": 0,
            "pathname": "",
            "filename": ""
        }
    }

    method log(level, msg) {
        if this.disabled { return }
        if !isEnabledFor(level) { return }
        record = makeRecord(level, msg)
        callHandlers(record)
    }

    method debug(msg) { log(DEBUG, msg) }
    method info(msg) { log(INFO, msg) }
    method warning(msg) { log(WARNING, msg) }
    method error(msg) { log(ERROR, msg) }
    method critical(msg) { log(CRITICAL, msg) }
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
    dotPos = name.rFind(".")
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
        root.setLevel(level)
    }
    if root.handlers().empty() {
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
}

# ============================================================
# Root Convenience Functions
# ============================================================
function debug(msg) { getLogger("").debug(msg) }
function info(msg) { getLogger("").info(msg) }
function warning(msg) { getLogger("").warning(msg) }
function error(msg) { getLogger("").error(msg) }
function critical(msg) { getLogger("").critical(msg) }

# Legacy compatibility
function levelName(level) { return getLevelName(level) }
function formatMessage(name, level, message) {
    return "[" + name + "] " + getLevelName(level) + ": " + message
}
