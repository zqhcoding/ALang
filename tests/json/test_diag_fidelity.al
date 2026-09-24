#!al
# Guard: JSON diagnostics and fidelity gaps (three sub-items, all currently
# deviating from the industry norm -- Python json is the reference):
#
# 1. JSONDecodeError messages carry no position. Python reports
#    "Expecting value: line 1 column 1 (char 0)". ALang reports only
#    "parse: invalid JSON" -- for a large document the user gets nothing to
#    locate the error with.
# 2. Trailing content after a complete JSON value is silently ignored:
#    json.loads("[] extra") returns [] instead of raising "Extra data"
#    (Python) -- a truncated/multi-document payload passes silently.
# 3. json.stringify degrades silently for non-serializable values: a module
#    namespace becomes {} (masquerading as an empty dict) and a function
#    becomes null. Python raises TypeError "not JSON serializable".
#
# Expected after fix: all three asserts pass.

import json

# -- 1. error position ----------------------------------------------------------
r = ""
try {
  json.parse("{\"a\": 1, \"b\": oops}")
} catch e : JSONDecodeError {
  r = e.message
}
assert(r.find("position") >= 0 || r.find("column") >= 0 || r.find("offset") >= 0,
       %"JSONDecodeError must carry a position, got: {r}")

# -- 2. trailing content (SPEC: default jsonc=true is lenient; jsonc=false
#      rejects trailing non-whitespace after the value) ----------------------
r = ""
try {
  json.loads("[] extra", false)
  assert(false, "strict trailing content after a JSON value must be rejected")
} catch e : JSONDecodeError {
  r = "rejected"
}
assert(r == "rejected", %"strict loads('[] extra') must raise, it returned a value instead")
lenient = json.loads("[] extra")
assert(type(lenient).name == "list" && lenient.len == 0,
       %"lenient default keeps trailing tolerance, got {type(lenient).name}")

# -- 3. stringify degradation ------------------------------------------------------
try {
  s = json.stringify(json)
  assert(false, %"stringify(module) must raise TypeError, returned: {s}")
} catch e : TypeError {
  assert(true, "module must be rejected as non-serializable")
}

<: "PASS: json diagnostics and fidelity"
