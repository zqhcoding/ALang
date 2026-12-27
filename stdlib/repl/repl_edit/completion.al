#!al
# Tab completion for the REPL. Candidates come from four pools: language
# keywords, builtin globals, REPL slash commands, and the names the session
# has defined (fed by balance.ScanUserNames). CompleteWord finds the word
# touching the cursor, filters the pools, and returns the longest common
# prefix to insert plus the full candidate list for display when the insert
# makes no progress (GNU readline behavior).

import math

KEYWORDS = [
    "return", "function", "class", "if", "elif", "else", "for", "while", "do",
    "inline", "static", "const", "break", "continue", "import", "as", "this",
    "try", "throw", "catch", "finally", "void", "yield", "graph", "ops",
    "extern", "co", "true", "false", "in", "and", "or", "not", "pass"
]

BUILTINS = [
    "print", "println", "eprint", "assert", "eval", "exec", "readLine",
    "type", "len", "range", "chr", "ord", "abs", "min", "max", "exit",
    "registerExitHandler", "input", "feedInput", "setRawMode", "readRaw",
    "waitGroup", "waitAll", "waitAny", "channel", "channelSelect", "panic",
    "recover", "mutex", "atomic", "coScope", "coroutines", "repr",
    "isinstance", "hasattr", "getattr", "setattr", "delattr", "hash", "id",
    "hex", "oct", "bin", "sorted", "reversed", "enumerate", "zip", "map",
    "filter", "sum", "iter", "next", "callable", "dir", "vars", "open",
    "format", "any", "all", "int", "float", "str", "bool", "bytes", "list",
    "set", "dict", "fstr"
]

COMMANDS = [
    "/", "/help", "/quit", "/history", "/clear", "/version", "/about",
    "/specials", "/status"
]

# The word touching the cursor: the run of name characters (plus a leading
# slash for REPL commands) ending exactly at cursorPos. Returns a dict with
# the word and the index it starts at; an empty word means nothing to do.
function WordAtCursor(chars, cursorPos) {
    start = cursorPos
    while start > 0 {
        c = chars[start - 1]
        if (c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c == "_" || (c >= "0" && c <= "9") || (c == "/" && start - 1 == 0) {
            start -= 1
        } else {
            break
        }
    }
    word = ""
    i = start
    while i < cursorPos {
        word = word + chars[i]
        i += 1
    }
    return {"word": word, "start": start}
}

function Candidates(prefix, userNames) {
    pool = []
    if prefix.startsWith("/") {
        for cmd : COMMANDS {
            if cmd.startsWith(prefix) {
                pool.append(cmd)
            }
        }
        return pool
    }
    for kw : KEYWORDS {
        if kw.startsWith(prefix) {
            pool.append(kw)
        }
    }
    for bi : BUILTINS {
        if bi.startsWith(prefix) {
            pool.append(bi)
        }
    }
    for name : userNames {
        if name.startsWith(prefix) && !pool.contains(name) {
            pool.append(name)
        }
    }
    return pool
}

# Longest common prefix of a non-empty candidate list. Every candidate
# starts with the typed word, so the result never runs shorter than it.
function CommonPrefix(cands, typedLen) {
    prefix = cands[0]
    i = 1
    while i < cands.len {
        cand = cands[i]
        keep = 0
        limit = prefix.len < cand.len ? prefix.len : cand.len
        while keep < limit && prefix[keep] == cand[keep] {
            keep += 1
        }
        prefix = prefix[0:keep]
        i += 1
    }
    return prefix
}

# Pack names into fixed-width columns sized to the longest entry, one row of
# candidates per line (readline's listMatches layout, simplified).
function ColumnLines(cands, cols) {
    if cands.len == 0 {
        return []
    }
    width = 0
    for c : cands {
        if c.len > width {
            width = c.len
        }
    }
    width += 2
    perRow = math.div(cols, width)
    if perRow < 1 {
        perRow = 1
    }
    lines = []
    row = ""
    count = 0
    for c : cands {
        pad = ""
        while pad.len < width - c.len {
            pad = pad + " "
        }
        row = row + c + pad
        count += 1
        if count == perRow {
            lines.append(row)
            row = ""
            count = 0
        }
    }
    if row.len > 0 {
        lines.append(row)
    }
    return lines
}
