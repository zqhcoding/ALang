# ALang logging module
#
# The default console sink is stderr: stdout is the render channel of
# fullscreen TUI apps, so an unconfigured logger must never write there.
#
# Usage:
#   import logging
#   logging.basicConfig(logging.DEBUG)
#   logging.basicConfig(level=logging.INFO, stream="stdout")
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

# Resolve a level argument to its int value. Known names map to the
# built-in constants, names registered through addLevelName map through a
# reverse lookup, and anything else (unknown name strings, floats, void) is
# a TypeError: an unresolved level stored on a logger or handler silently
# kills the whole logger chain (every isEnabledFor comparison fails), so
# the mistake must surface at the setLevel call instead.
function _resolveLevel(level) {
    tname = type(level).name
    if tname == "str" {
        if level == "NOTSET" { return NOTSET }
        if level == "DEBUG" { return DEBUG }
        if level == "INFO" { return INFO }
        if level == "WARNING" { return WARNING }
        if level == "ERROR" { return ERROR }
        if level == "CRITICAL" { return CRITICAL }
        _initLevelNames()
        for k : _levelToName.keys() {
            if _levelToName[k] == level { return k }
        }
        throw TypeError(%"logging: unknown level '{level}'")
    }
    if tname != "int" {
        throw TypeError("logging: level must be an int or a level name string")
    }
    return level
}

# Default line shape: "LEVELNAME: message", prefixed with "[name] " for a
# named logger. Shared by the no-formatter path and the formatter-failure
# fallback so a broken custom formatter keeps the same visible shape.
function _defaultLine(record) {
    name = record.get("name", "")
    lvl = record.get("levelname", "")
    msg = record.get("message", "")
    if name == void || name.len == 0 {
        return lvl + ": " + msg
    }
    return "[" + name + "] " + lvl + ": " + msg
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

    # Tolerant field reads: pid/tid/coroid are stamped into every record
    # produced by the logger, but format() also accepts hand-built records
    # (tests, user code); every read uses .get() with a default so a minimal
    # record still formats instead of raising on a missing key.
    method _recordValues(record) {
        return [
            str(record.get("name", "")),
            str(record.get("levelname", "")),
            str(record.get("message", "")),
            str(record.get("asctime", "")),
            str(record.get("funcName", "")),
            str(record.get("pathname", "")),
            str(record.get("filename", "")),
            str(record.get("lineno", 0)),
            str(record.get("level", 0)),
            str(record.get("pid", 0)),
            str(record.get("tid", 0)),
            str(record.get("coroid", 0))
        ]
    }

    # Single-pass token substitution. The format string is scanned left to
    # right and unmatched text is copied verbatim; substitution values are
    # never re-scanned, so a message that itself contains token-like text
    # stays literal. Style escapes (%% / {{ }} / $$) emit one literal char.
    method _renderTokens(msg, pairs) {
        escSeq1 = ""
        escChar1 = ""
        escSeq2 = ""
        escChar2 = ""
        if _style == "%" {
            escSeq1 = "%%"
            escChar1 = "%"
        } elif _style == "{" {
            escSeq1 = "{{"
            escChar1 = "{"
            escSeq2 = "}}"
            escChar2 = "}"
        } elif _style == "$" {
            escSeq1 = "$$"
            escChar1 = "$"
        }
        out = ""
        i = 0
        n = msg.len
        while i < n {
            if escSeq1 != "" && msg.slice(i, i + 2) == escSeq1 {
                out = out + escChar1
                i = i + 2
                continue
            }
            if escSeq2 != "" && msg.slice(i, i + 2) == escSeq2 {
                out = out + escChar2
                i = i + 2
                continue
            }
            matched = false
            for kv : pairs {
                tok = kv[0]
                if msg.slice(i, i + tok.len) == tok {
                    out = out + kv[1]
                    i = i + tok.len
                    matched = true
                    break
                }
            }
            if !matched {
                out = out + msg.slice(i, i + 1)
                i = i + 1
            }
        }
        return out
    }

    method format(record) {
        if usesTime() {
            record["asctime"] = time.strftime(_datefmt, record.get("created", time.time()))
        }
        v = _recordValues(record)
        pairs = []
        if _style == "%" {
            pairs = [
                ["%(name)s", v[0]],
                ["%(levelname)s", v[1]],
                ["%(message)s", v[2]],
                ["%(asctime)s", v[3]],
                ["%(funcName)s", v[4]],
                ["%(pathname)s", v[5]],
                ["%(filename)s", v[6]],
                ["%(lineno)d", v[7]],
                ["%(levelno)d", v[8]],
                ["%(pid)d", v[9]],
                ["%(tid)d", v[10]],
                ["%(coroid)d", v[11]]
            ]
        } elif _style == "{" {
            pairs = [
                ["{name}", v[0]],
                ["{levelname}", v[1]],
                ["{message}", v[2]],
                ["{asctime}", v[3]],
                ["{funcName}", v[4]],
                ["{pathname}", v[5]],
                ["{filename}", v[6]],
                ["{lineno}", v[7]],
                ["{levelno}", v[8]],
                ["{pid}", v[9]],
                ["{tid}", v[10]],
                ["{coroid}", v[11]]
            ]
        } elif _style == "$" {
            pairs = [
                ["$name", v[0]],
                ["$levelname", v[1]],
                ["$message", v[2]],
                ["$asctime", v[3]],
                ["$funcName", v[4]],
                ["$pathname", v[5]],
                ["$filename", v[6]],
                ["$lineno", v[7]],
                ["$levelno", v[8]],
                ["$pid", v[9]],
                ["$tid", v[10]],
                ["$coroid", v[11]],
                ["${name}", v[0]],
                ["${levelname}", v[1]],
                ["${message}", v[2]],
                ["${asctime}", v[3]],
                ["${funcName}", v[4]],
                ["${pathname}", v[5]],
                ["${filename}", v[6]],
                ["${lineno}", v[7]],
                ["${levelno}", v[8]],
                ["${pid}", v[9]],
                ["${tid}", v[10]],
                ["${coroid}", v[11]]
            ]
        }
        return _renderTokens(_fmt, pairs)
    }
}

# ---------- Handler (base) ----------
class _Handler {
    _level = NOTSET
    _formatter = void
    _formatWarned = false
    _sinkWarned = false

    method setLevel(level) {
        _level = _resolveLevel(level)
    }

    method setFormatter(formatter) {
        _formatter = formatter
        _formatWarned = false
    }

    method format(record) {
        if _formatter != void {
            return _formatter.format(record)
        }
        return _defaultLine(record)
    }

    # A sink failure must never take the app down. Report the cause once per
    # handler (like java.util.logging.ErrorManager), then keep mirroring every
    # record to stderr so it stays visible.
    method _degradeToStderr(record, err) {
        if !_sinkWarned {
            hname = type(this).name
            kind = type(err).name
            msg = str(err)
            eprint(%"[logging] {hname} sink failed ({kind}): {msg}\n")
            _sinkWarned = true
        }
        line = record.get("formatted", "")
        if line == void || line == "" {
            line = _defaultLine(record)
        }
        eprint(line + "\n")
    }

    method handle(record) {
        if record["level"] >= _level {
            # A broken custom formatter must never kill the caller: report the
            # cause once, then degrade to the built-in default shape and keep
            # the record flowing to the handler.
            try {
                # Use this.format explicitly: a bare format(record) would resolve to
                # the global format(x, spec) intrinsic, not this method.
                record["formatted"] = this.format(record)
            } catch e {
                if !_formatWarned {
                    hname = type(this).name
                    kind = type(e).name
                    msg = str(e)
                    eprint(%"[logging] {hname} formatter failed ({kind}): {msg}\n")
                    _formatWarned = true
                }
                record["formatted"] = _defaultLine(record)
            }
            emit(record)
        }
    }

    method emit(record) {
    }

    method close() {
    }
}

# ---------- StreamHandler ----------
# Console handler over one of the two process streams. The default target is
# stderr: stdout is the render channel of fullscreen TUI apps, so records from
# an unconfigured logger must never land there. Hosts that own the whole
# terminal (CLI tools, tests) opt into stdout explicitly via
# StreamHandler("stdout") or config("stdout").
class _StreamHandler(_Handler) {
    _target = "stderr"

    # Kept required: class-method parameter defaults reject the void literal
    # (implementation), so callers pass void/""/stdout/stderr
    # explicitly. void and "" keep the current target.
    method config(stream) {
        if stream == void || stream == "" {
            return this
        }
        if type(stream).name != "str" {
            throw TypeError("StreamHandler config: stream must be a str")
        }
        if stream != "stdout" && stream != "stderr" {
            throw ValueError(%"StreamHandler config: invalid stream '{stream}' (expected 'stdout' or 'stderr')")
        }
        _target = stream
        return this
    }

    method emit(record) {
        if _target == "stdout" {
            <: record["formatted"] + "\n"
        } else {
            eprint(record["formatted"] + "\n")
        }
    }
}

# ---------- FileHandler ----------
# The configured filename is treated as an strftime pattern: the active file
# name is the pattern expanded to the current local time, so names without
# directives pass through unchanged. The handler switches to a new file
# whenever the expansion changes (e.g. a daily switch for "%Y%m%d"); the
# switch is lazy and triggered by the first emit after the change, and the
# previous file is left in place. A literal % in a filename must be
# written as %%.
class _FileHandler(_Handler) {
    _pattern = ""
    _filename = ""
    _mode = "a"
    _file = void

    method config(filename, mode) {
        if filename != void { _pattern = filename }
        if mode != void { _mode = mode }
        _sinkWarned = false
        return this
    }

    # Release the open handle when the pattern expansion no longer matches
    # the active file name, so the next emit opens the new target.
    method _syncTarget() {
        if _file == void {
            return
        }
        if time.strftime(_pattern, time.time()) != _filename {
            _file.close()
            _file = void
        }
    }

    method _ensureOpen() {
        if _file == void {
            _filename = time.strftime(_pattern, time.time())
            _file = fs.open(_filename, _mode)
        }
    }

    method emit(record) {
        try {
            _syncTarget()
            _ensureOpen()
            if _file != void {
                _file.write(record["formatted"] + "\n")
            }
        } catch e {
            # A logging sink failure (missing directory, full disk, denied
            # permission) must never take the app down.
            _degradeToStderr(record, e)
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
        if filename != void { _pattern = filename }
        if mode != void { _mode = mode }
        if maxBytes != void { _maxBytes = maxBytes }
        if backupCount != void { _backupCount = backupCount }
        _currentSize = 0
        _sinkWarned = false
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
        try {
            _syncTarget()
            if _file == void {
                _currentSize = 0
            }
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
        } catch e {
            # Sink failures degrade to stderr; logging never crashes the app.
            _degradeToStderr(record, e)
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
        if filename != void { _pattern = filename }
        if when != void { _when = when }
        if interval != void { _interval = interval }
        if backupCount != void { _backupCount = backupCount }
        if utc != void { _utc = utc }
        _lastRollover = time.time()
        _sinkWarned = false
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
        try {
            _syncTarget()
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
        } catch e {
            # Sink failures degrade to stderr; logging never crashes the app.
            _degradeToStderr(record, e)
        }
    }
}

# ---------- HTTPHandler ----------
class _HTTPHandler(_Handler) {
    _url = ""
    _method = "POST"

    method config(url, httpMethod) {
        if url != void { _url = url }
        if httpMethod != void { _method = httpMethod }
        _sinkWarned = false
        return this
    }

    method emit(record) {
        try {
            headers = {"Content-Type": "text/plain"}
            http.post(_url, record["formatted"], headers)
        } catch e {
            # A network sink failure must never kill the caller.
            _degradeToStderr(record, e)
        }
    }
}

# ---------- SocketHandler ----------
class _SocketHandler(_Handler) {
    _host = ""
    _port = 0

    method config(host, port) {
        if host != void { _host = host }
        if port != void { _port = port }
        _sinkWarned = false
        return this
    }

    method emit(record) {
        sock = void
        try {
            sock = socket.tcpConnect(_host, _port)
            if sock != void {
                socket.tcpSend(sock, record["formatted"] + "\n")
            }
        } catch e {
            # A network sink failure must never kill the caller.
            _degradeToStderr(record, e)
        } finally {
            if sock != void {
                try {
                    socket.tcpClose(sock)
                } catch ce {
                    # A close failure is already covered by the sink diagnostic.
                }
            }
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
            # Python-style fallback: lastResort decides by its own level
            # (WARNING); the logger's effective level is irrelevant here
            # because the record already passed log()'s level check.
            try {
                lastResort.handle(record)
            } catch e {
                kind = type(e).name
                msg = str(e)
                eprint(%"[logging] lastResort failed ({kind}): {msg}\n")
            }
        }
    }

    method callHandlersRec(record) {
        # Presence-based like CPython: any handler attached along the chain
        # (even one that filters the record by level) suppresses lastResort.
        hadHandler = _handlers.len > 0
        i = 0
        while i < _handlers.len {
            try {
                _handlers[i].handle(record)
            } catch e {
                # A user-supplied or broken handler must never kill the caller.
                kind = type(e).name
                msg = str(e)
                eprint(%"[logging] handler failed ({kind}): {msg}\n")
                line = record.get("formatted", "")
                if line != void && line != "" {
                    eprint(line + "\n")
                }
            }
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

function StreamHandler(stream = void) {
    return _StreamHandler().config(stream)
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
    parent = void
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
# Parameter order groups "level -> format -> output": level is the only
# required argument, fmt/style belong together, and filename/filemode/stream
# form the mutually exclusive output group.
function basicConfig(level, fmt = void, style = "%", filename = void, filemode = "a", stream = void) {
    if filename != void && stream != void && stream != "" {
        throw ValueError("basicConfig: 'filename' and 'stream' are mutually exclusive")
    }
    root = getLogger("")
    if level != void {
        root.setLevel(_resolveLevel(level))
    }
    # Close the outgoing handler set before dropping the references: a file
    # handler replaced by a later basicConfig call must release its handle,
    # otherwise the old sink stays open for the rest of the process.
    for h : root.handlers() {
        if h != void {
            h.close()
        }
    }
    root.clearHandlers()
    handler = void
    if filename != void {
        if filemode == void { filemode = "a" }
        handler = FileHandler()
        handler.config(filename, filemode)
    } else {
        handler = StreamHandler(stream)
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

# Fallback handler used when no handler is attached along the logger chain:
# WARNING and above go to stderr, so failures stay visible with zero setup.
# A handler that filters the record by level still counts as attached and
# suppresses this fallback (CPython semantics).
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
