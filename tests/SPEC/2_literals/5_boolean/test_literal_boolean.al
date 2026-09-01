#!al

# §2.5: boolean literals

t = true
f = false

assert(t)
<: "PASS: true literal\n"

assert(!f)
<: "PASS: false literal\n"

# not operator on booleans
assert(!not true)
<: "PASS: not true == false\n"

# Boolean literal word-boundary check: identifiers starting with "true"/"false"
# must NOT be lexed as boolean literals + identifiers.
trueValue = 42
falseValue = 99
trueish = 7
falseish = 3
true_ = 100
false_ = 200
assert(trueValue == 42, "trueValue should be 42")
assert(falseValue == 99, "falseValue should be 99")
assert(trueish == 7, "trueish should be 7")
assert(falseish == 3, "falseish should be 3")
assert(true_ == 100, "true_ should be 100")
assert(false_ == 200, "false_ should be 200")
assert(type(trueValue).name == "int", "trueValue should be int, got: " + type(trueValue).name)
assert(type(falseValue).name == "int", "falseValue should be int, got: " + type(falseValue).name)
<: "PASS: boolean prefix identifiers\n"
