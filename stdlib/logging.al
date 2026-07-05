# Log level constants
DEBUG = 10
INFO = 20
WARNING = 30
ERROR = 40
CRITICAL = 50

# Module-level state
_loggers = {}
_rootLevel = WARNING

# Helper: get level name string
function levelName(level) {
    if level == DEBUG { return "DEBUG" }
    if level == INFO { return "INFO" }
    if level == WARNING { return "WARNING" }
    if level == ERROR { return "ERROR" }
    if level == CRITICAL { return "CRITICAL" }
    return "LEVEL" + level
}

# Helper: format a log message
function formatMessage(name, level, message) {
    lvl = levelName(level)
    return "[" + name + "] " + lvl + ": " + message
}

# Helper: get or create a named logger dict
function ensureLogger(name) {
    if _loggers.contains(name) {
        return _loggers[name]
    }
    loggerDict = {"name": name, "level": WARNING}
    _loggers.put(name, loggerDict)
    return loggerDict
}

# Root logger output function
function rootLog(level, message) {
    if level >= _rootLevel {
        formatted = formatMessage("root", level, message)
        <: formatted + "\n"
    }
}

# Named logger output function
function namedLog(name, level, message) {
    loggerDict = ensureLogger(name)
    lvl = loggerDict["level"]
    if lvl == void { lvl = _rootLevel }
    if level >= lvl {
        formatted = formatMessage(name, level, message)
        <: formatted + "\n"
    }
}

# Configure root logger
function basicConfig(level) {
    _rootLevel = level
}

# Get a named logger (returns dict)
function getLogger(name) {
    return ensureLogger(name)
}

# Convenience functions for root logger
function debug(message) { rootLog(DEBUG, message) }
function info(message) { rootLog(INFO, message) }
function warning(message) { rootLog(WARNING, message) }
function error(message) { rootLog(ERROR, message) }
function critical(message) { rootLog(CRITICAL, message) }
