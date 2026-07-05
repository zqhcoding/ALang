#!al
# Test native class plugin mechanism (Counter)

function TestCounterCreate() {
    <: "TestCounterCreate:\n"
    c = Counter(5)
    assert(c.value == 5)
    <: "  PASS\n"
}

function TestCounterDefault() {
    <: "TestCounterDefault:\n"
    c = Counter()
    assert(c.value == 0)
    <: "  PASS\n"
}

function TestCounterMultiple() {
    <: "TestCounterMultiple:\n"
    c1 = Counter(10)
    c2 = Counter(20)
    assert(c1.value == 10)
    assert(c2.value == 20)
    <: "  PASS\n"
}

function Main() {
    TestCounterCreate()
    TestCounterDefault()
    TestCounterMultiple()
    <: "\n=== All Counter Native Class Tests Passed ===\n"
}
Main()
