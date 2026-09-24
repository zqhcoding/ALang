#!al
# SPEC 18.1.1: throw accepts arbitrary values, so `throw {"k": 1}` compiles
# and executes like `throw t` with a dict variable does. The parser used to
# treat a left brace after `throw` as the end of the bare-rethrow statement,
# misparsing the dict literal as a block. Fixed: `{` starts a value
# expression; only `}` terminates the bare-rethrow form.

d = {}
try {
  throw {"k": 1}
} catch e : dict {
  d = e
}
assert(type(d).name == "dict", %"catch filter must match the thrown dict, got {type(d).name}")
assert(d["k"] == 1, "thrown dict payload must round-trip")

# A dict thrown directly (uncaught) propagates as the raw value; catch it
# upstream to verify the throw statement itself compiled a value throw.
ok = ""
try {
  try {
    throw {"a": 2}
  } catch {
    ok = "inner-bare"
  }
} catch e {
  ok = "outer"
}
assert(ok == "inner-bare", %"throw {dict} must execute as a value throw, got {ok}")

<: "PASS: throw dict literal"
