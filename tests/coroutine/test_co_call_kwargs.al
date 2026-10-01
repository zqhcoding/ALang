# Keyword arguments in co calls (SPEC 13.1): a module-level function callee
# resolves its keyword arguments statically (same de-kwargs contract as a
# plain call); every other callee shape is rejected at compile time with a
# guiding error (see the companion .expected file for those shapes).

function Double(v) {
  return v * 2
}

function Sum3(a, b, c) {
  return a + b + c
}

function Defaults(a, b = 10) {
  return a + b
}

# 1. all-keyword form binds by name.
h1 = co Double(v = 21)
assert(h1.result == 42, "kw co call: " + str(h1.result))

# 2. positional + keyword mix.
h2 = co Sum3(1, c = 3, b = 2)
assert(h2.result == 6, "mixed co call: " + str(h2.result))

# 3. keyword reorder.
h3 = co Sum3(c = 30, b = 20, a = 10)
assert(h3.result == 60, "reordered co call: " + str(h3.result))

# 4. defaults fill the unfilled slots (de-kwargs contract).
h4 = co Defaults(b = 5, a = 1)
assert(h4.result == 6, "kw with default: " + str(h4.result))

# 5. positional-only forms keep working.
h5 = co Double(50)
assert(h5.result == 100, "positional co call: " + str(h5.result))

# 6. closure / anonymous-literal callees keep the positional contract.
f = function(v) { return v * 3 }
h6 = co f(14)
assert(h6.result == 42, "closure co call: " + str(h6.result))
h7 = co function(v) { return v + 1 }(41)
assert(h7.result == 42, "anon tail co call: " + str(h7.result))

# 7. duplicate provision is a compile-time error shape; the same de-kwargs
#    validation as plain calls applies (wrong name / double fill / overflow
#    each fail the build - pinned by the .expected companion).
print("PASS co call kwargs")
