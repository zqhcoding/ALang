#!al
# SPEC 16.11 json.parse typed exceptions -- RED until typed exception infra lands.
#
# REQUIRED BEHAVIOR (per A_LANG_SPECIFICATION.md SPEC 16.11 + SPEC 8.3.3):
#   json.parse must throw catchable typed exceptions instead of returning void:
#     - non-string argument              -> TypeError
#     - invalid JSON / empty string      -> JSONDecodeError
#     - jsonc=false + trailing non-ws    -> JSONDecodeError
#     - NaN / Infinity (both modes)      -> JSONDecodeError
#   JSONDecodeError carries:
#     .message (str, base Exception attr), .position (int byte offset),
#     .line (int, 1-based), .col (int, 1-based), .doc (str, original text)
#   `catch e : JSONDecodeError` / `catch e : TypeError` must type-filter correctly.
#
# WHY THIS IS CURRENTLY RED (requirement spec for the exception work):
#   - modules/json/json_adapter.cc JsonParse returns MakeVoid() on failure and
#     on non-string args instead of throwing; registered with argCount=1 so the
#     strict flag is not plumbed through yet.
#   - GetSlotTypeStr(SlotException) returns "exception" for every exception, so
#     `catch e : JSONDecodeError` can never match.
#   - InstGetAttr for Exception slots only knows message/filename/lineno/
#     colStart/colLen -- position/line/col/doc are not yet exposed.
# Do NOT delete this test; it is the acceptance criteria for the feature.
import json

# ------------------------------------------------------------------
# Regression: valid parse still works (guards against over-correction)
# ------------------------------------------------------------------
_d = json.parse("{\"a\": 1}")
assert(type(_d).name == "dict")
assert(_d["a"] == 1)

# ------------------------------------------------------------------
# 1. Non-string argument -> TypeError
# ------------------------------------------------------------------
_typeThrew = false
try {
    json.parse(42)
} catch e : TypeError {
    _typeThrew = true
} catch e {
    # wrong type -- must not match JSONDecodeError or generic
}
assert(_typeThrew)

# void argument is also not a string
_voidThrew = false
try {
    json.parse(void)
} catch e : TypeError {
    _voidThrew = true
} catch e {
}
assert(_voidThrew)

# ------------------------------------------------------------------
# 2. Empty string -> JSONDecodeError with .doc == ""
# ------------------------------------------------------------------
_emptyThrew = false
try {
    json.parse("")
} catch e : JSONDecodeError {
    _emptyThrew = true
    assert(type(e.message).name == "str")
    assert(e.doc == "")
    assert(e.position >= 0)
    assert(e.line >= 1)
    assert(e.col >= 1)
} catch e {
    <: "  FAIL  empty parse threw wrong type: " + type(e).name
    assert(false)
}
assert(_emptyThrew)

# ------------------------------------------------------------------
# 3. Malformed JSON -> JSONDecodeError with full error context
#    Error on line 2 of a multiline doc, so .line/.col are 1-based.
# ------------------------------------------------------------------
_doc = "{\n  \"x\": 1,\n}"
_decThrew = false
try {
    json.parse(_doc, jsonc=false)
} catch e : JSONDecodeError {
    _decThrew = true
    # base Exception attr
    assert(type(e.message).name == "str")
    assert(e.message.len > 0)
    # JSONDecodeError extras (SPEC 8.3.3)
    assert(e.doc == _doc)          # original JSON text preserved
    assert(e.position >= 0)        # byte offset
    assert(e.line >= 1)            # 1-based
    assert(e.col >= 1)             # 1-based
    # the error points at the stray comma itself (not the '}' after it)
    assert(e.line == 2)
    assert(e.col == 9)
    assert(e.position == 10)
} catch e {
    <: "  FAIL  malformed parse threw wrong type: " + type(e).name
    assert(false)
}
assert(_decThrew)

# ------------------------------------------------------------------
# 4. jsonc=false rejects trailing non-whitespace data
# ------------------------------------------------------------------
_trailThrew = false
try {
    json.parse("{\"x\": 1} extra", jsonc=false)
} catch e : JSONDecodeError {
    _trailThrew = true
    assert(e.doc == "{\"x\": 1} extra")
    # error points at the first non-whitespace char after the value ('e')
    assert(e.position == 9)
    assert(e.line == 1)
    assert(e.col == 10)
} catch e {
    assert(false)
}
assert(_trailThrew)

# ------------------------------------------------------------------
# 5. default jsonc=true tolerates trailing non-whitespace data
# ------------------------------------------------------------------
_trailLoose = json.parse("{\"x\": 1} extra")
assert(type(_trailLoose).name == "dict")
assert(_trailLoose["x"] == 1)

# ------------------------------------------------------------------
# 6. NaN / Infinity always rejected, in both modes
# ------------------------------------------------------------------
_nanThrew = false
try {
    json.parse("NaN")
} catch e : JSONDecodeError {
    _nanThrew = true
} catch e {
    assert(false)
}
assert(_nanThrew)

_nanLooseThrew = false
try {
    json.parse("NaN", jsonc=true)
} catch e : JSONDecodeError {
    _nanLooseThrew = true
} catch e {
    assert(false)
}
assert(_nanLooseThrew)

_infThrew = false
try {
    json.parse("Infinity")
} catch e : JSONDecodeError {
    _infThrew = true
} catch e {
    assert(false)
}
assert(_infThrew)

# ------------------------------------------------------------------
# 7. Strict mode (jsonc=false) rejects trailing comma / comments
# ------------------------------------------------------------------
_tcThrew = false
try {
    json.parse("{\"a\": 1,}", jsonc=false)
} catch e : JSONDecodeError {
    _tcThrew = true
} catch e {
    assert(false)
}
assert(_tcThrew)

# default jsonc=true tolerates comments
_commentLoose = json.parse("{\n  // comment\n  \"a\": 1,\n}")
assert(type(_commentLoose).name == "dict")
assert(_commentLoose["a"] == 1)

# ------------------------------------------------------------------
# 8. Whitespace after valid JSON is legal (both modes)
# ------------------------------------------------------------------
_ws = json.parse("{\"x\": 1}  \n\t ")
assert(type(_ws).name == "dict")
assert(_ws["x"] == 1)

# ------------------------------------------------------------------
# 9. Trailing comma offset points at the comma itself (jsonc=false)
#    Regression: cJSON reports the char after the trailing comma (the
#    closing '}'/']'), which shifted .line to the next line. Offset must
#    step back to the comma across intervening whitespace.
# ------------------------------------------------------------------
# single-line object trailing comma
try {
    json.parse('{"a": 1,}', jsonc=false)
    assert(false)
} catch e : JSONDecodeError {
    # ',' is at index 7 (1-based line 1 col 8)
    assert(e.position == 7)
    assert(e.line == 1)
    assert(e.col == 8)
} catch e {
    assert(false)
}

# single-line array trailing comma
try {
    json.parse('[1, 2,]', jsonc=false)
    assert(false)
} catch e : JSONDecodeError {
    # ',' is at index 5 (1-based line 1 col 6)
    assert(e.position == 5)
    assert(e.line == 1)
    assert(e.col == 6)
} catch e {
    assert(false)
}

# multi-line object trailing comma: comma on line 2, NOT the '}' on line 3
try {
    json.parse("{\n  \"x\": 1,\n}", jsonc=false)
    assert(false)
} catch e : JSONDecodeError {
    assert(e.position == 10)
    assert(e.line == 2)
    assert(e.col == 9)
} catch e {
    assert(false)
}

# ------------------------------------------------------------------
# 10. jsonc=false rejects trailing non-whitespace data at exact offset
# ------------------------------------------------------------------
# non-whitespace immediately after the value
try {
    json.parse('{"x": 1}x', jsonc=false)
    assert(false)
} catch e : JSONDecodeError {
    assert(e.position == 8)  # 'x'
    assert(e.line == 1)
    assert(e.col == 9)
} catch e {
    assert(false)
}

# non-whitespace after intervening whitespace
try {
    json.parse('{"x": 1}   junk', jsonc=false)
    assert(false)
} catch e : JSONDecodeError {
    assert(e.position == 11)  # 'j'
    assert(e.line == 1)
    assert(e.col == 12)
} catch e {
    assert(false)
}

# ------------------------------------------------------------------
# 11. jsonc=true (default) tolerates trailing non-whitespace data
# ------------------------------------------------------------------
_r = json.parse('{"x": 1} extra')
assert(type(_r).name == "dict")
assert(_r["x"] == 1)
_r2 = json.parse('[1, 2] trailing')
assert(type(_r2).name == "list")
assert(_r2.len == 2)
assert(_r2[0] == 1)
assert(_r2[1] == 2)
