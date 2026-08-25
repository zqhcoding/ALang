#!al
# SPEC §12.3.10 json.parse typed exceptions — RED until typed exception infra lands.
#
# REQUIRED BEHAVIOR (per A_LANG_SPECIFICATION.md §12.3.10 + §27.3):
#   json.parse must throw catchable typed exceptions instead of returning void:
#     - non-string argument              -> TypeError
#     - invalid JSON / empty string      -> JSONDecodeError
#     - strict=true + trailing non-ws    -> JSONDecodeError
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
#     colStart/colLen — position/line/col/doc are not yet exposed.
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
    # wrong type — must not match JSONDecodeError or generic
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
    json.parse(_doc)
} catch e : JSONDecodeError {
    _decThrew = true
    # base Exception attr
    assert(type(e.message).name == "str")
    assert(e.message.len > 0)
    # JSONDecodeError extras (§27.3)
    assert(e.doc == _doc)          # original JSON text preserved
    assert(e.position >= 0)        # byte offset
    assert(e.line >= 1)            # 1-based
    assert(e.col >= 1)             # 1-based
    # the error is on the line with the stray comma
    assert(e.line == 2)
    assert(e.col >= 1)
} catch e {
    <: "  FAIL  malformed parse threw wrong type: " + type(e).name
    assert(false)
}
assert(_decThrew)

# ------------------------------------------------------------------
# 4. strict=true (default) rejects trailing non-whitespace data
# ------------------------------------------------------------------
_trailThrew = false
try {
    json.parse("{\"x\": 1} extra")
} catch e : JSONDecodeError {
    _trailThrew = true
    assert(e.doc == "{\"x\": 1} extra")
} catch e {
    assert(false)
}
assert(_trailThrew)

# ------------------------------------------------------------------
# 5. strict=false tolerates trailing non-whitespace data
# TODO: mismatch — impl has no strict param yet (JsonParse argCount=1);
#       loose mode must parse the leading value and ignore trailing data.
# ------------------------------------------------------------------
_trailLoose = json.parse("{\"x\": 1} extra", strict=false)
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
    json.parse("NaN", strict=false)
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
# 7. Strict mode rejects trailing comma / comments
# ------------------------------------------------------------------
_tcThrew = false
try {
    json.parse("{\"a\": 1,}")
} catch e : JSONDecodeError {
    _tcThrew = true
} catch e {
    assert(false)
}
assert(_tcThrew)

# TODO: mismatch — vendored cJSON parser has no comment support (comment
#       skipping only exists in cJSON_Minify); loose-mode comment tolerance
#       is pending. Keep as desired behavior per §12.3.10.
_commentLoose = json.parse("{\n  // comment\n  \"a\": 1,\n}", strict=false)
assert(type(_commentLoose).name == "dict")
assert(_commentLoose["a"] == 1)

# ------------------------------------------------------------------
# 8. Whitespace after valid JSON is legal (both modes)
# ------------------------------------------------------------------
_ws = json.parse("{\"x\": 1}  \n\t ")
assert(type(_ws).name == "dict")
assert(_ws["x"] == 1)
