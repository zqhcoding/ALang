#!al
# Guard: json deep documents hit the decode depth bound with a typed error
# for both container shapes, duplicate object keys collapse to the last value
# at the first key's position, whitespace-only input throws with position
# attributes, surrogate-pair escapes decode to one codepoint while a lone
# surrogate fails the parse, bytes input is rejected as a type error, the
# stringify key contract renders float keys as strings and drops bool keys,
# embedded NUL bytes escape as \u00xx instead of truncating the payload, a
# raw NUL inside a string literal hits the raw-control-byte rejection, and a
# trailing NUL is tolerated like any other trailing noise in the lenient
# default mode.
import json

failures = ""

# Arm 1: deep array and deep object parsing stop at the decode depth bound.
deepArr = "[".repeat(1500) + "]".repeat(1500)
deepObj = '{"k":'.repeat(1500) + "1" + "}".repeat(1500)
for doc : [deepArr, deepObj] {
    raised = false
    try {
        json.parse(doc)
    } catch e : JSONDecodeError {
        raised = true
    } catch e {
        failures += "deep document threw the wrong type; "
    }
    if !raised {
        failures += "deep document did not stop at the depth bound; "
    }
}

# Arm 2: duplicate keys collapse to the last value at the first position.
d = json.parse('{"a": 1, "b": 9, "a": 2}')
if d.len != 2 || d["a"] != 2 || d["b"] != 9 {
    failures += "duplicate-key decode broke; got: " + str(d) + "; "
}

# Arm 3: whitespace-only input throws with position attributes.
raised = false
try {
    json.parse("   \n\t")
} catch e : JSONDecodeError {
    raised = true
    if e.line < 1 || e.col < 1 {
        failures += "whitespace-only error lost its position; "
    }
}
if !raised {
    failures += "whitespace-only parse did not throw; "
}

# Arm 4: surrogate pairs decode to one codepoint; a lone surrogate fails.
pair = json.parse('"\\ud83d\\ude00"')
if pair.len != 1 {
    failures += "surrogate pair must decode to one codepoint; got len " + str(pair.len) + "; "
}
raised = false
try {
    json.parse('"\\ud83d"')
} catch e : JSONDecodeError {
    raised = true
}
if !raised {
    failures += "lone surrogate must fail the parse; "
}

# Arm 5: bytes input is a type error.
raised = false
try {
    json.parse(b"{}")
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "bytes input must raise TypeError; "
}

# Arm 6: stringify key contract - float keys render as strings, bool keys drop.
fd = {1.5: "f", true: "b"}
enc = json.stringify(fd)
if enc != '{"1.5":"f"}' {
    failures += "stringify key contract broke; got: " + enc + "; "
}

# Arm 7: embedded NUL escapes instead of truncating the payload.
nulStr = "a" + chr(0) + "b"
enc = json.stringify([nulStr])
if !enc.contains("\\u0000") {
    failures += "embedded NUL must escape as \\u0000; got: " + enc + "; "
}

# Arm 8: raw NUL inside a string literal is rejected by the control-byte rule.
raised = false
try {
    json.parse('["a' + chr(0) + 'b"]')
} catch e : JSONDecodeError {
    raised = str(e).contains("raw control byte")
}
if !raised {
    failures += "raw NUL inside a string must hit the control-byte rejection; "
}

# Arm 9: trailing NUL is tolerated like other trailing noise (lenient default).
first = json.parse('{"k": "v"}' + chr(0) + '{"injected": true}')
if first.len != 1 || first["k"] != "v" {
    failures += "trailing-NUL lenient parse broke; got: " + str(first) + "; "
}

assert(failures == "", failures)
<: "test_json_deep_dup_nul_surrogate: PASS"
