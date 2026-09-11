# Test that identifiers starting with keyword names are NOT parsed as keywords.
# This was a serious bug: MatchBoolean used strstr (prefix match) without
# checking word boundaries, so "trueCmd" was lexed as bool "true" + ident "Cmd".
# Similarly, keyword TraverseKwTable had a guard but MatchBoolean did not.

import sys

# --- Boolean literal prefix identifiers ---
trueValue = 42
falseValue = 99
trueish = 7
falseish = 3
trueCmd = "cmd1"
falseCmd = "cmd2"
true_ = 100
false_ = 200
truly = "yes"
falsely = "no"

assert(trueValue == 42, "trueValue should be 42, got: " + str(trueValue))
assert(falseValue == 99, "falseValue should be 99, got: " + str(falseValue))
assert(trueish == 7, "trueish should be 7, got: " + str(trueish))
assert(falseish == 3, "falseish should be 3, got: " + str(falseish))
assert(trueCmd == "cmd1", "trueCmd should be 'cmd1'")
assert(falseCmd == "cmd2", "falseCmd should be 'cmd2'")
assert(true_ == 100, "true_ should be 100, got: " + str(true_))
assert(false_ == 200, "false_ should be 200, got: " + str(false_))
assert(truly == "yes", "truly should be 'yes'")
assert(falsely == "no", "falsely should be 'no'")

# --- Boolean literal in expressions ---
x = trueValue + falseValue
assert(x == 141, "trueValue + falseValue should be 141, got: " + str(x))
y = trueish * 3
assert(y == 21, "trueish * 3 should be 21, got: " + str(y))

# --- Boolean literal as function argument ---
function Add(a, b) { return a + b }
result = Add(trueValue, falseValue)
assert(result == 141, "Add(trueValue, falseValue) should be 141, got: " + str(result))

# --- Boolean literal as attribute receiver (method call on var) ---
str1 = "hello"
assert(str1.len == 5)

# --- Actual boolean literals still work ---
t = true
f = false
assert(t == true, "t should be true")
assert(f == false, "f should be false")
assert(type(t).name == "bool", "type of true should be bool")
assert(type(f).name == "bool", "type of false should be bool")

# --- Keyword prefix identifiers (non-boolean) ---
# These keywords should also not match as prefixes
functionValue = 50
returnValue = 60
ifCondition = true
forLoop = [1, 2, 3]
whileLoop = "w"
breakOut = 1
continueLoop = 2
classType = "C"
importPath = "p"
returnVal = returnValue + functionValue
assert(returnVal == 110, "returnValue + functionValue should be 110, got: " + str(returnVal))
assert(ifCondition == true, "ifCondition should be true")
assert(forLoop.len == 3, "forLoop should have len 3")
assert(whileLoop == "w", "whileLoop should be 'w'")
assert(breakOut == 1, "breakOut should be 1")
assert(continueLoop == 2, "continueLoop should be 2")
assert(classType == "C", "classType should be 'C'")
assert(importPath == "p", "importPath should be 'p'")

# --- void prefix ---
voidValue = 42
voidResult = voidValue * 2
assert(voidResult == 84, "voidValue * 2 should be 84, got: " + str(voidResult))

# --- not operator prefix (keyword operator) ---
notValue = 5
notResult = notValue + 3
assert(notResult == 8, "notValue + 3 should be 8, got: " + str(notResult))

# --- Keywords still work as keywords ---
if true {
  assert(true, "if true should work")
}
for i : [1, 2, 3] {
  assert(i >= 1, "for loop should work, i=" + str(i))
}
function Foo() { return 42 }
assert(Foo() == 42, "function keyword should work")

print("test_keyword_prefix_identifiers: ALL PASSED")
