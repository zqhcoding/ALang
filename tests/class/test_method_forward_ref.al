#!al
# Test: forward references in class methods
# Methods defined later should be callable from methods defined earlier.

# ─── Test 1: Basic forward reference (A1 calls A2 defined later) ──────────────
function TestBasicForwardRef() {
    <: "  TestBasicForwardRef: "
    class Foo {
        function A1() { return A2() }
        function A2() { return 42 }
    }
    f = Foo()
    result = f.A1()
    assert(result == 42)
    <: "PASS\n"
}

# ─── Test 2: Chain forward reference (A1→A2→A3, all forward) ─────────────────
function TestChainForwardRef() {
    <: "  TestChainForwardRef: "
    class Chain {
        function Step1() { return Step2() }
        function Step2() { return Step3() }
        function Step3() { return "done" }
    }
    ch = Chain()
    result = ch.Step1()
    assert(result == "done")
    <: "PASS\n"
}

# ─── Test 3: Forward reference with arguments and return values ──────────────
function TestForwardRefWithArgs() {
    <: "  TestForwardRefWithArgs: "
    class Calc {
        function Compute(x, y) { return Add(x, y) }
        function Add(a, b) { return a + b }
    }
    c = Calc()
    result = c.Compute(10, 20)
    assert(result == 30)
    <: "PASS\n"
}

# ─── Test 4: Mixed forward/backward references ───────────────────────────────
function TestMixedRefs() {
    <: "  TestMixedRefs: "
    class Mix {
        function Forward1() { return Forward2() + "!" }
        function Backward() { return "ok" }
        function Forward2() { return Backward() }
    }
    m = Mix()
    result = m.Forward1()
    assert(result == "ok!")
    <: "PASS\n"
}

# --- Test 5: Method forward reference ---
function TestConstructorForwardRef() {
    <: "  TestConstructorForwardRef: "
    class Builder {
        data = ""
        function Build(s) { Set(s) }  # Set is defined below (forward reference)
        function Set(s) { data = s }
    }
    b = Builder("hello")  # binds "hello" to data
    assert(b.data == "hello")
    b.Build("world")
    assert(b.data == "world")
    <: "PASS\n"
}

# ─── Test 6: Inherited method forward reference ─────────────────────────────
function TestInheritedForwardRef() {
    <: "  TestInheritedForwardRef: "
    class Base {
        function Greet() { return "hello" }
    }
    class Child(Base) {
        function Run() { return Greet() + " world" }
    }
    c = Child()
    result = c.Run()
    assert(result == "hello world")
    <: "PASS\n"
}

# ─── Test 7: Three deep forward reference ───────────────────────────────────
function TestDeepForwardRef() {
    <: "  TestDeepForwardRef: "
    class Deep {
        function L1() { return L2() }
        function L2() { return L3() }
        function L3() { return L4() }
        function L4() { return 123 }
    }
    d = Deep()
    result = d.L1()
    assert(result == 123)
    <: "PASS\n"
}

# ─── Test 8: Forward ref to method that reads attributes ─────────────────────
function TestForwardRefWithAttrs() {
    <: "  TestForwardRefWithAttrs: "
    class Counter {
        count = 0
        function IncAndGet() {
            Inc()
            return Get()
        }
        function Inc() { count = count + 1 }
        function Get() { return count }
    }
    c = Counter()
    result = c.IncAndGet()
    assert(result == 1)
    <: "PASS\n"
}

# ─── Test 9: Circular mutual forward references ─────────────────────────────
function TestMutualForwardRef() {
    <: "  TestMutualForwardRef: "
    class Pair {
        function First() { return Second() }
        function Second() { return "mutual" }
    }
    p = Pair()
    result = p.First()
    assert(result == "mutual")
    <: "PASS\n"
}

# ─── Test 10: Forward ref combined with this. explicit call ─────────────────
function TestForwardRefAndThis() {
    <: "  TestForwardRefAndThis: "
    class Worker {
        function Do() { return this.Help() }
        function Help() { return "helped" }
    }
    w = Worker()
    result = w.Do()
    assert(result == "helped")
    <: "PASS\n"
}

# ─── Test 11: Multiple methods all calling each other forward ───────────────
function TestMultiForwardRef() {
    <: "  TestMultiForwardRef: "
    class Multi {
        function A() { return B() + C() }
        function B() { return C() }
        function C() { return "X" }
    }
    m = Multi()
    result = m.A()
    assert(result == "XX")
    <: "PASS\n"
}

# ─── Test 12: Forward ref inside if/for blocks ──────────────────────────────
function TestForwardRefInControlFlow() {
    <: "  TestForwardRefInControlFlow: "
    class Processor {
        function Process(items) {
            result = []
            for item : items {
                if item > 0 {
                    result.append(Transform(item))
                }
            }
            return result
        }
        function Transform(x) { return x * 10 }
    }
    p = Processor()
    result = p.Process([-1, 2, -3, 4])
    assert(result.len == 2)
    assert(result[0] == 20)
    assert(result[1] == 40)
    <: "PASS\n"
}

# ─── Main ────────────────────────────────────────────────────────────────────
<: "=== Class Method Forward Reference Tests ===\n"

TestBasicForwardRef()
TestChainForwardRef()
TestForwardRefWithArgs()
TestMixedRefs()
TestConstructorForwardRef()
TestInheritedForwardRef()
TestDeepForwardRef()
TestForwardRefWithAttrs()
TestMutualForwardRef()
TestForwardRefAndThis()
TestMultiForwardRef()
TestForwardRefInControlFlow()

<: "\n=== All Tests Passed ===\n"
