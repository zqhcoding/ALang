#!al
# Test ternary conditional operator (spec 4.9): ? :

function TestBasicTernary() {
    r1 = true ? 10 : 20
    assert(r1 == 10, %"true ? 10 : 20 = {r1}")
    r2 = false ? 10 : 20
    assert(r2 == 20, %"false ? 10 : 20 = {r2}")
}

function TestTernaryWithExpression() {
    x = 5
    tryExpr = x > 3 ? 100 : 200
    assert(tryExpr == 100, %"x > 3 ? 100 : 200 = {tryExpr}")
    a = 10
    b = 20
    tryVal = true ? a + b : a - b
    assert(tryVal == 30, %"true ? a+b : a-b = {tryVal}")
    tryVal = false ? a + b : a - b
    assert(tryVal == -10, %"false ? a+b : a-b = {tryVal}")
}

function TestNestedTernary() {
    val = 15
    tryNested = val < 10 ? 1 : val < 20 ? 2 : 3
    assert(tryNested == 2, %"nested ternary = {tryNested}")
    tryNested = val < 10 ? 1 : val < 12 ? 2 : 3
    assert(tryNested == 3, %"nested ternary (2) = {tryNested}")
    tryNested = val < 20 ? 1 : val < 22 ? 2 : 3
    assert(tryNested == 1, %"nested ternary (3) = {tryNested}")
}

function TestTernaryInStatement() {
    result = 5 > 3 ? "yes" : "no"
    assert(result == "yes", %"statement ternary = {result}")
    inlineVal = 10 > 5 ? "greater" : "less or equal"
    assert(inlineVal == "greater", %"inline ternary = {inlineVal}")
}

function TestTernaryLaziness() {
    calls = 0

    function Bump(tag) {
        extern calls
        calls = calls + 1
        return tag
    }

    r = true ? Bump("t") : Bump("f")
    assert(r == "t", "then branch selected")
    assert(calls == 1, %"only the selected branch runs, got {calls}")
    r = false ? Bump("t") : Bump("f")
    assert(r == "f", "else branch selected")
    assert(calls == 2, %"still one branch per evaluation, got {calls}")
}

function TestTernaryPrecedence() {
    r = 1 || false ? "x" : "y"
    assert(r == "x", %"ternary below ||: {r}")
    r = false ? "A" : true ? "B" : "C"
    assert(r == "B", %"right associative: {r}")
    nested = (1 > 0 ? 10 : 20) + 1
    assert(nested == 11, %"parenthesized ternary: {nested}")
}

<: "=== Ternary Operator Tests ===\n"
TestBasicTernary()
TestTernaryWithExpression()
TestNestedTernary()
TestTernaryInStatement()
TestTernaryLaziness()
TestTernaryPrecedence()
<: "PASS: all ternary tests passed\n"
