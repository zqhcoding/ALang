#!al
# Multi-line input detection and user-name scanning for the REPL.
# NeedsContinuation reports whether the accumulated statement text can end
# here: unbalanced brackets, an unterminated string or comment, or a trailing
# operator/comma all ask for a continuation line. ScanUserNames collects the
# names a session has defined (assignments, function/class declarations) so
# Tab completion can offer them.

# Continue scanning when any of these hold at the end of the text:
# - a bracket depth is positive ({} () []);
# - the text ends inside a string ("..." '...' """...""" '''...''' f"...")
#   or inside a // # /* */ comment;
# - the last significant character is an operator, comma, colon, or dot that
#   cannot legally terminate a statement.
function NeedsContinuation(text) {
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
    if paren > 0 || brace > 0 || bracket > 0 {
        return true
    }
    if state != "code" {
        return true
    }
    return "+-*/%<>=&|?:.!~".contains(lastSig)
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
