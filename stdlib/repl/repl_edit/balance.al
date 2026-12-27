#!al
# Multi-line input detection and user-name scanning for the REPL.
# NeedsContinuation reports whether the accumulated statement text can end
# here: unbalanced brackets, an unterminated string or comment, or a trailing
# operator/comma all ask for a continuation line. ScanStatement is the shared
# one-pass scanner behind those rules; EndsInCodeContext tells the loop
# whether a trailing backslash would sit in plain code, which gates the
# shell-style explicit-join rule. ScanUserNames collects the names a session
# has defined (assignments, function/class declarations) so Tab completion
# can offer them.

# One scan pass over statement text with the lexer-like states the
# continuation rules need. Returns a dict of the bracket depths (paren,
# brace, bracket), the final state ("code", a string state, or a comment
# state), and the last significant code character (lastSig).
function ScanStatement(text) {
    paren = 0
    brace = 0
    bracket = 0
    # code | lineComment | blockComment | dq | sq | tpl3dq | tpl3sq
    state = "code"
    i = 0
    n = text.len
    lastSig = ""
    while i < n {
        c = text[i]
        if state == "code" {
            if c == "#" {
                state = "lineComment"
            } else if c == "/" && i + 1 < n && text[i + 1] == "/" {
                state = "lineComment"
                i += 1
            } else if c == "/" && i + 1 < n && text[i + 1] == "*" {
                state = "blockComment"
                i += 1
            } else if c == "\"" {
                if i + 2 < n && text[i + 1] == "\"" && text[i + 2] == "\"" {
                    state = "tpl3dq"
                    i += 2
                } else {
                    state = "dq"
                }
            } else if c == "'" {
                if i + 2 < n && text[i + 1] == "'" && text[i + 2] == "'" {
                    state = "tpl3sq"
                    i += 2
                } else {
                    state = "sq"
                }
            } else if c == "(" {
                paren += 1
                lastSig = c
            } else if c == ")" {
                if paren > 0 { paren -= 1 }
                lastSig = c
            } else if c == "{" {
                brace += 1
                lastSig = c
            } else if c == "}" {
                if brace > 0 { brace -= 1 }
                lastSig = c
            } else if c == "[" {
                bracket += 1
                lastSig = c
            } else if c == "]" {
                if bracket > 0 { bracket -= 1 }
                lastSig = c
            } else if c != " " && c != "\t" && c != "\r" && c != "\n" {
                lastSig = c
            }
        } else if state == "lineComment" {
            if c == "\n" { state = "code" }
        } else if state == "blockComment" {
            if c == "*" && i + 1 < n && text[i + 1] == "/" {
                state = "code"
                i += 1
            }
        } else if state == "dq" || state == "sq" {
            if c == "\\" {
                i += 1
            } else if (state == "dq" && c == "\"") || (state == "sq" && c == "'") {
                state = "code"
                lastSig = "\""
            }
            # A raw newline inside a quoted string keeps the string state:
            # ALang strings span physical lines, so the statement continues
            # until the closing quote arrives.
        } else if state == "tpl3dq" {
            if c == "\\" {
                i += 1
            } else if c == "\"" && i + 2 < n && text[i + 1] == "\"" && text[i + 2] == "\"" {
                state = "code"
                lastSig = "\""
                i += 2
            }
        } else if state == "tpl3sq" {
            if c == "\\" {
                i += 1
            } else if c == "'" && i + 2 < n && text[i + 1] == "'" && text[i + 2] == "'" {
                state = "code"
                lastSig = "'"
                i += 2
            }
        }
        i += 1
    }
    return {"paren": paren, "brace": brace, "bracket": bracket, "state": state, "lastSig": lastSig}
}

# Continue scanning when any of these hold at the end of the text:
# - a bracket depth is positive ({} () []);
# - the text ends inside a string ("..." '...' """...""" '''...''' f"...")
#   or inside a // # /* */ comment;
# - the last significant character is an operator, comma, colon, or dot that
#   cannot legally terminate a statement.
function NeedsContinuation(text) {
    s = ScanStatement(text)
    if s["paren"] > 0 || s["brace"] > 0 || s["bracket"] > 0 {
        return true
    }
    if s["state"] != "code" {
        return true
    }
    return "+-*/%<>=&|?:.!~".contains(s["lastSig"])
}

# True when text ends in plain code context: not inside a string literal or
# a comment. The trailing-backslash join rule fires only there, so a
# backslash that is string or comment content is never mistaken for a
# continuation request.
function EndsInCodeContext(text) {
    return ScanStatement(text)["state"] == "code"
}

# Number of backslashes that close the line from the right. The join rule
# treats an odd run as a continuation request (the last backslash escapes
# the newline, the rest are literal - the shell parity rule); an even run is
# literal content throughout.
function TrailingBackslashRun(line) {
    i = line.len
    while i > 0 && line[i - 1] == "\\" {
        i -= 1
    }
    return line.len - i
}

# Collect names the session defines, for Tab completion. Two shapes count:
# `function Name` / `class Name` declarations, and `name =` assignments
# (the '=' lookahead excludes ==, <=, >=, != and => spellings). Attribute
# writes through a dot (this.x = 1) register the receiver only, which is
# harmless for completion; the list keeps first-seen order.
function ScanUserNames(text, known) {
    words = []
    prev = ""
    i = 0
    n = text.len
    while i < n {
        c = text[i]
        if (c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c == "_" {
            word = ""
            j = i
            while j < n {
                cj = text[j]
                if (cj >= "a" && cj <= "z") || (cj >= "A" && cj <= "Z") || cj == "_" || (cj >= "0" && cj <= "9") {
                    word = word + cj
                    j += 1
                } else {
                    break
                }
            }
            isDef = prev == "function" || prev == "class"
            if isDef || NextIsAssign(text, j) {
                if !words.contains(word) {
                    words.append(word)
                }
            }
            prev = word
            i = j
            continue
        }
        if c != " " && c != "\t" && c != "\n" && c != "\r" {
            prev = c
        }
        i += 1
    }
    for w : words {
        if !known.contains(w) {
            known.append(w)
        }
    }
}

# True when the token starting at position i is followed (after optional
# spaces) by a single '=' that is not part of ==, <=, >=, !=, =>.
function NextIsAssign(text, i) {
    n = text.len
    while i < n && (text[i] == " " || text[i] == "\t") {
        i += 1
    }
    if i >= n || text[i] != "=" {
        return false
    }
    if i + 1 < n && (text[i + 1] == "=" || text[i + 1] == ">") {
        return false
    }
    if i > 0 && (text[i - 1] == "=" || text[i - 1] == "<" || text[i - 1] == ">" || text[i - 1] == "!" || text[i - 1] == "+" || text[i - 1] == "-" || text[i - 1] == "*" || text[i - 1] == "/") {
        return false
    }
    return true
}
