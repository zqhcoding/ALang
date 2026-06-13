# Code syntax tokenizer for TUI rendering
# Simple state machine that colors keywords, strings, comments, numbers
# Supports Python, JavaScript, C, and A-Lang

import ansi

# Keyword lists per language
_KW_PY = ["def", "class", "if", "elif", "else", "for", "while", "return", "import", "from", "as", "with", "try", "except", "finally", "raise", "yield", "lambda", "pass", "break", "continue", "and", "or", "not", "in", "is", "True", "False", "None", "self", "print", "async", "await", "global", "nonlocal"]
_KW_JS = ["function", "const", "let", "var", "if", "else", "for", "while", "return", "import", "export", "class", "new", "this", "typeof", "instanceof", "try", "catch", "finally", "throw", "async", "await", "yield", "switch", "case", "default", "break", "continue", "true", "false", "null", "undefined", "void", "of", "in"]
_KW_C  = ["int", "void", "char", "float", "double", "long", "short", "unsigned", "signed", "if", "else", "for", "while", "do", "return", "struct", "enum", "union", "typedef", "const", "static", "extern", "inline", "sizeof", "switch", "case", "default", "break", "continue", "goto", "auto", "register", "volatile", "restrict", "NULL", "bool", "true", "false"]
_KW_AL = ["function", "class", "if", "elif", "else", "while", "for", "return", "import", "as", "try", "catch", "throw", "finally", "break", "continue", "graph", "tensor", "void", "true", "false", "null", "this", "super", "new", "in"]

# Comment styles per language
_CM_PY = {"single": "#", "multiStart": "", "multiEnd": ""}
_CM_JS = {"single": "//", "multiStart": "/*", "multiEnd": "*/"}
_CM_C  = {"single": "//", "multiStart": "/*", "multiEnd": "*/"}
_CM_AL = {"single": "#", "multiStart": "", "multiEnd": ""}

# Token type color map
_COLORS = {
    "keyword":  ansi.RGB(86, 156, 214),
    "string":   ansi.RGB(206, 145, 120),
    "comment":  ansi.RGB(106, 153, 85),
    "number":   ansi.RGB(181, 206, 168),
    "operator": "",
    "punctuation": "",
    "identifier": "",
    "whitespace": ""
}

function TokenColor(tokenType) {
    color = _COLORS.get(tokenType, "")
    return color
}

function GetKeywords(language) {
    if language == "python" || language == "py" { return _KW_PY }
    else if language == "javascript" || language == "js" { return _KW_JS }
    else if language == "c" || language == "cpp" || language == "c++" { return _KW_C }
    else if language == "alang" || language == "al" { return _KW_AL }
    return []
}

function GetCommentStyle(language) {
    if language == "python" || language == "py" { return _CM_PY }
    else if language == "javascript" || language == "js" { return _CM_JS }
    else if language == "c" || language == "cpp" || language == "c++" { return _CM_C }
    else if language == "alang" || language == "al" { return _CM_AL }
    return {"single": "#", "multiStart": "", "multiEnd": ""}
}

# Tokenize a single line of source code
function TokenizeLine(source, language) {
    if source == void { source = "" }
    keywords = GetKeywords(language)
    cmStyle = GetCommentStyle(language)
    tokens = []
    pos = 0

    while pos < source.len {
        # Multi-line comment start (skip if no multi-line comments)
        cmMultiStart = cmStyle["multiStart"]
        if cmMultiStart.len > 0 && pos + cmMultiStart.len <= source.len {
            prefix = source.slice(pos, pos + cmMultiStart.len)
            if prefix == cmMultiStart {
                tokens.append({"text": source.slice(pos, source.len), "tokenType": "comment"})
                return tokens
            }
        }

        # Single-line comment
        cmSingle = cmStyle["single"]
        if cmSingle.len > 0 && pos + cmSingle.len <= source.len {
            prefix = source.slice(pos, pos + cmSingle.len)
            if prefix == cmSingle {
                tokens.append({"text": source.slice(pos, source.len), "tokenType": "comment"})
                return tokens
            }
        }

        # String literal (double or single quotes)
        ch = source[pos]
        if ch == "\"" || ch == "'" {
            quote = ch
            str = ch
            pos = pos + 1
            while pos < source.len {
                c = source[pos]
                str = str + c
                pos = pos + 1
                if c == quote { break }
                # Escape sequences
                if c == "\\" && pos < source.len {
                    str = str + source[pos]
                    pos = pos + 1
                }
            }
            tokens.append({"text": str, "tokenType": "string"})
            continue
        }

        # Number
        if ch >= "0" && ch <= "9" {
            num = ""
            hasDot = false
            while pos < source.len {
                c = source[pos]
                if c >= "0" && c <= "9" {
                    num = num + c
                    pos = pos + 1
                }
                else if c == "." && hasDot == false {
                    hasDot = true
                    num = num + c
                    pos = pos + 1
                }
                else { break }
            }
            tokens.append({"text": num, "tokenType": "number"})
            continue
        }

        # Identifier or keyword
        if (ch >= "a" && ch <= "z") || (ch >= "A" && ch <= "Z") || ch == "_" {
            ident = ""
            while pos < source.len {
                c = source[pos]
                if (c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || (c >= "0" && c <= "9") || c == "_" {
                    ident = ident + c
                    pos = pos + 1
                }
                else { break }
            }
            # Check if keyword
            isKw = false
            for kw : keywords {
                if ident == kw { isKw = true }
            }
            if isKw {
                tokens.append({"text": ident, "tokenType": "keyword"})
            } else {
                tokens.append({"text": ident, "tokenType": "identifier"})
            }
            continue
        }

        # Whitespace
        if ch == " " || ch == "\t" {
            ws = ""
            while pos < source.len {
                c = source[pos]
                if c == " " || c == "\t" {
                    ws = ws + c
                    pos = pos + 1
                }
                else { break }
            }
            tokens.append({"text": ws, "tokenType": "whitespace"})
            continue
        }

        # Operators and punctuation
        tokens.append({"text": ch, "tokenType": "punctuation"})
        pos = pos + 1
    }
    return tokens
}

# Tokenize full source code (multi-line)
function TokenizeCode(source, language) {
    if source == void { source = "" }
    if language == void { language = "" }
    if language.len == 0 {
        # No language: return entire source as identifier tokens
        lines = source.split("\n")
        result = []
        for line : lines {
            result.append({"text": line, "tokenType": "identifier"})
        }
        return result
    }
    lines = source.split("\n")
    result = []
    inMultiComment = false
    cmStyle = GetCommentStyle(language)
    cmMultiEnd = cmStyle["multiEnd"]

    for line : lines {
        if inMultiComment {
            endPos = line.find(cmMultiEnd)
            if endPos >= 0 {
                inMultiComment = false
                commentText = line.slice(0, endPos + cmMultiEnd.len)
                rest = line.slice(endPos + cmMultiEnd.len, line.len)
                result.append({"text": commentText, "tokenType": "comment"})
                # Tokenize the rest of the line normally
                restTokens = TokenizeLine(rest, language)
                for t : restTokens {
                    result.append(t)
                }
            } else {
                result.append({"text": line, "tokenType": "comment"})
            }
            continue
        }

        # Check if line starts multi-line comment
        cmMultiStart = cmStyle["multiStart"]
        if cmMultiStart.len > 0 && line.find(cmMultiStart) >= 0 {
            startPos = line.find(cmMultiStart)
            # Tokenize before comment start
            if startPos > 0 {
                before = line.slice(0, startPos)
                beforeTokens = TokenizeLine(before, language)
                for t : beforeTokens {
                    result.append(t)
                }
            }
            # Check if comment ends on same line
            endPos = line.find(cmMultiEnd, startPos + cmMultiStart.len)
            if endPos >= 0 {
                commentText = line.slice(startPos, endPos + cmMultiEnd.len)
                result.append({"text": commentText, "tokenType": "comment"})
                rest = line.slice(endPos + cmMultiEnd.len, line.len)
                restTokens = TokenizeLine(rest, language)
                for t : restTokens {
                    result.append(t)
                }
            } else {
                result.append({"text": line.slice(startPos, line.len), "tokenType": "comment"})
                inMultiComment = true
            }
            continue
        }

        # Regular line
        lineTokens = TokenizeLine(line, language)
        for t : lineTokens {
            result.append(t)
        }
    }
    return result
}
