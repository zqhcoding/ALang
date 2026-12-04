#!al
# Guard: the json parse/encode family honors the documented contracts. JSONC
# trailing commas survive comments between the comma and the closing brace,
# both parse modes validate number literals and string control bytes, the
# encoder bounds its nesting like the parser, modify refuses edits through
# duplicate-key objects and add without a value, error positions count
# codepoints and point at rejected tokens, and circular encoding fails with
# a catchable ValueError every round.
import json

failures = ""

# Arm 1: JSONC trailing comma with comments before the closing brace.
r = json.parse("{ \"a\": 1, // tail\n}", true)
if str(r) != "{a: 1}" {
    failures += "jsonc trailing comma before a line comment broke; got: " + str(r) + "; "
}
r = json.parse("{ \"a\": 1, /* tail */ }", true)
if str(r) != "{a: 1}" {
    failures += "jsonc trailing comma before a block comment broke; got: " + str(r) + "; "
}
r = json.parse("[1, // one\n2 /* two */\n]", true)
if str(r) != "[1, 2]" {
    failures += "jsonc array trailing comma with comments broke; got: " + str(r) + "; "
}

# Arm 2: number literals and string control bytes are validated.
for bad : ["01", "1.", "-1e", "1.2.3", "+1"] {
    raised = false
    try {
        json.parse(bad, false)
    } catch e : JSONDecodeError {
        raised = true
    }
    if !raised {
        failures += "loose parse accepted invalid number: " + bad + "; "
    }
    raised = false
    try {
        json.parse(bad, true)
    } catch e : JSONDecodeError {
        raised = true
    }
    if !raised {
        failures += "jsonc parse accepted invalid number: " + bad + "; "
    }
}
raised = false
ctrl = chr(1)
raised = false
try {
    json.parse("\"a" + ctrl + "b\"", false)
} catch e : JSONDecodeError {
    raised = true
}
if !raised {
    failures += "raw control byte inside a string was accepted; "
}
r = json.parse("-0.5", false)
if r != -0.5 {
    failures += "valid negative float broke; got: " + str(r) + "; "
}
r = json.parse("1e2", false)
if r != 100 {
    failures += "valid exponent broke; got: " + str(r) + "; "
}

# Arm 3: the encoder bounds its nesting like the parser.
deep = 1
for i : range(4000) {
    deep = [deep]
}
raised = false
try {
    json.stringify(deep)
} catch e : ValueError {
    raised = true
}
if !raised {
    failures += "stringify accepted extreme nesting without a bound; "
}

# Arm 4: modify refuses an edit path through a duplicate-key object.
raised = false
try {
    json.modify("{\"a\": {\"x\": 1, \"x\": 2}}", [{"op": "set", "path": ["a", "x"], "value": 9}])
} catch e : JsonEditError {
    raised = true
}
if !raised {
    failures += "modify edited a duplicate-key object without a diagnostic; "
}

# Arm 5: add requires a value on objects and arrays.
raised = false
try {
    json.modify("{\"arr\": [1]}", [{"op": "add", "path": ["arr"]}])
} catch e : JsonEditError {
    raised = true
}
if !raised {
    failures += "array add without a value inserted null; "
}
raised = false
try {
    json.modify("{\"b\": {}}", [{"op": "add", "path": ["b", "c"]}])
} catch e : JsonEditError {
    raised = true
}
if !raised {
    failures += "object add without a value inserted null; "
}

# Arm 6: error positions are codepoint-based and point at the token.
try {
    json.parse("{\"caf" + chr(0xE9) + " x\": tru}")
} catch e : JSONDecodeError {
    if e.col > e.position + 1 {
        failures += "error column counted bytes instead of codepoints; got col=" + str(e.col) +
                    " pos=" + str(e.position) + "; "
    }
}
try {
    json.parse("[NaN]", true)
} catch e : JSONDecodeError {
    if e.position == 0 {
        failures += "NaN rejection lost the token position; "
    }
}

# Arm 7: scan/locate offsets are codepoint indexes on multi-byte documents.
ri = chr(0x65E5)
d = json.locate("{\"" + ri + "\": 1}", [ri])
if d == void || d["start"] != 6 {
    failures += "locate offsets desynced from ALang indexing; got: " + str(d) + "; "
}

# Arm 8: circular encoding fails catchably every round.
l = []
l.append(l)
rounds = 0
for i : range(50) {
    try {
        json.stringify(l)
    } catch e : ValueError {
        rounds += 1
    }
}
if rounds != 50 {
    failures += "circular stringify raised " + str(rounds) + "/50; "
}

assert(failures == "", failures)
<: "test_json_parse_encode_family: PASS"
