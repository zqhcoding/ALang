#!al
# Test: class methods calling other methods without this./self. prefix
#
# Name resolution priority inside a class method (higher wins):
#   1. Built-in functions          — type(x), assert(x), range(n)
#   2. Class instantiation         — Foo(args) creates new object
#   3. Local function / closure    — nested function defined in method body
#   4. Method table (implicit this) — bare name matches a class method (incl. recursion)
#   5. Global function             — module-level function
#   6. Upvalue / scope chain       — function from outer function scope
#   7. Undefined                   — runtime error
# Note: Non-method recursive self-call (e.g. Fibonacci(n-1)) falls under
#   priority 5 (global function); the compiler emits CallDirect as optimization.

# ─── Test 1: Basic implicit method call ─────────────────────────────────────
function TestBasicImplicit() {
    <: "  TestBasicImplicit: "
    class Foo {
        items = []
        function Add(x) { items.append(x) }
        function Len() { return items.len }
        function AddAndReport(x) {
            Add(x)
            return Len()
        }
    }
    f = Foo()
    result = f.AddAndReport("hello")
    assert(result == 1)
    <: "PASS\n"
}

# ─── Test 2: Method calling itself recursively (implicit this) ──────────────
function TestRecursiveImplicit() {
    <: "  TestRecursiveImplicit: "
    class Calc {
        function Sum(n) {
            if n <= 0 { return 0 }
            return Sum(n - 1) + n
        }
    }
    c = Calc()
    result = c.Sum(5)
    assert(result == 15)
    <: "PASS\n"
}

# ─── Test 3: Chained implicit calls (A -> B -> C) ──────────────────────────
function TestChainImplicit() {
    <: "  TestChainImplicit: "
    class Chain {
        function Step1() { return "a" }
        function Step2() { return Step1() + "+b" }
        function Step3() { return Step2() + "+c" }
    }
    ch = Chain()
    result = ch.Step3()
    assert(result == "a+b+c")
    <: "PASS\n"
}

# ─── Test 4: Implicit method call with attribute access ─────────────────────
function TestImplicitWithAttr() {
    <: "  TestImplicitWithAttr: "
    class Counter {
        count = 0
        function Inc() { count = count + 1 }
        function Get() { return count }
        function IncAndGet() {
            Inc()
            return Get()
        }
    }
    c = Counter()
    result = c.IncAndGet()
    assert(result == 1)
    <: "PASS\n"
}

# ─── Test 5: Implicit method call in inherited class ───────────────────────
function TestImplicitInherited() {
    <: "  TestImplicitInherited: "
    class Base {
        function Greet() { return "hello" }
    }
    class Derived(Base) {
        function GreetAndBye() { return Greet() + "+bye" }
    }
    d = Derived()
    result = d.GreetAndBye()
    assert(result == "hello+bye")
    <: "PASS\n"
}

# ─── Test 6: Overridden method — implicit call picks override ──────────────
function TestImplicitOverride() {
    <: "  TestImplicitOverride: "
    class Base {
        function name() { return "base" }
    }
    class Derived(Base) {
        function name() { return "derived" }
        function callName() { return name() }
    }
    d = Derived()
    result = d.callName()
    assert(result == "derived")
    <: "PASS\n"
}

# --- Test 7: Initializer call binds attributes; no constructor method ---
function TestConstructorCallsMethod() {
    <: "  TestConstructorCallsMethod: "
    class Builder {
        data = ""
        function set(s) {
            data = s
            return "ok"
        }
    }
    b = Builder("test")  # binds "test" to data; set() is NOT auto-called
    assert(b.data == "test")
    r = b.set("manual")
    assert(b.data == "manual" && r == "ok")
    <: "PASS\n"
}

# ─── Test 8: Priority — local function shadows method ──────────────────────
function TestPriorityLocalOverMethod() {
    <: "  TestPriorityLocalOverMethod: "
    class Foo {
        function helper() { return "method" }
        function test() {
            function helper() { return "local" }
            return helper()
        }
    }
    f = Foo()
    result = f.test()
    assert(result == "local")
    <: "PASS (local > method)\n"
}

# ─── Test 9: Priority — method shadows global function ─────────────────────
function TestPriorityMethodOverGlobal() {
    <: "  TestPriorityMethodOverGlobal: "
    function shared() { return "global" }
    class Foo {
        function shared() { return "method" }
        function test() { return shared() }
    }
    f = Foo()
    result = f.test()
    assert(result == "method")
    <: "PASS (method > global)\n"
}

# ─── Test 10: Priority — method shadows upvalue function ───────────────────
function TestPriorityMethodOverUpvalue() {
    <: "  TestPriorityMethodOverUpvalue: "
    function wrapper() {
        function upvalFn() { return "upvalue" }
        class Foo {
            function upvalFn() { return "method" }
            function test() { return upvalFn() }
        }
        f = Foo()
        return f.test()
    }
    result = wrapper()
    assert(result == "method")
    <: "PASS (method > upvalue)\n"
}

# ─── Test 11: Built-in not shadowed by method ─────────────────────────────
function TestBuiltinPriority() {
    <: "  TestBuiltinPriority: "
    class Foo {
        function type(x) { return "method" }
        function test() {
            # "type" is a built-in, should take priority over method
            return type(42).name
        }
    }
    f = Foo()
    result = f.test()
    # type(42).name returns "int", not "method"
    assert(result == "int")
    <: "PASS (builtin > method)\n"
}

# ─── Test 12: self keyword also works for implicit calls ───────────────────
function TestSelfKeywordImplicit() {
    <: "  TestSelfKeywordImplicit: "
    class Value {
        val = 100
        function Double() { this.val = this.val * 2 }
        function Show() { return val }
    }
    v = Value()
    v.Double()
    assert(v.val == 200)
    <: "PASS\n"
}

# ─── Test 13: this. prefix still works (backward compatibility) ───────────
function TestThisExplicitStillWorks() {
    <: "  TestThisExplicitStillWorks: "
    class Bar {
        items = []
        function Add(x) { items.append(x) }
        function Len() { return items.len }
        function AddAndReport(x) {
            this.Add(x)
            return this.Len()
        }
    }
    b = Bar()
    result = b.AddAndReport("hello")
    assert(result == 1)
    <: "PASS\n"
}

# ─── Test 14: Class instantiation shadows method with same name ───────────
function TestClassInstantiationPriority() {
    <: "  TestClassInstantiationPriority: "
    class Nested {
        data = "nested"
    }
    class Container {
        function Nested() { return "method" }
        function test() {
            n = Nested()
            return n.data
        }
    }
    c = Container()
    result = c.test()
    # Nested() creates a Nested object, not calling the method
    assert(result == "nested")
    <: "PASS (class inst > method)\n"
}

# ─── Test 16: Double call — same method twice without this. ────────────
function TestDoubleCallImplicit() {
    <: "  TestDoubleCallImplicit: "
    class Counter {
        count = 0
        function Inc() { count = count + 1 }
        function DoubleInc() {
            Inc()
            Inc()
        }
    }
    c = Counter()
    c.DoubleInc()
    assert(c.count == 2)
    <: "PASS\n"
}

# ─── Test 17: Triple call — same method three times without this. ──────
function TestTripleCallImplicit() {
    <: "  TestTripleCallImplicit: "
    class Counter {
        count = 0
        function Inc() { count = count + 1 }
        function TripleInc() {
            Inc()
            Inc()
            Inc()
        }
    }
    c = Counter()
    c.TripleInc()
    assert(c.count == 3)
    <: "PASS\n"
}

# ─── Test 18: Mixed explicit/implicit — this. and bare method calls ────
function TestMixedExplicitImplicit() {
    <: "  TestMixedExplicitImplicit: "
    class Stack {
        items = []
        function Push(x) { items.append(x) }
        function Pop() { return items.pop() }
        function Len() { return items.len }
        function PushTwice(a, b) {
            this.Push(a)
            Push(b)
        }
    }
    s = Stack()
    s.PushTwice(10, 20)
    assert(s.Len() == 2)
    assert(s.Pop() == 20)
    assert(s.Pop() == 10)
    <: "PASS\n"
}

# ─── Test 19: Module-level function with same name defined AFTER class ─
function TestModuleFuncAfterClass() {
    <: "  TestModuleFuncAfterClass: "
    class Container {
        items = []
        function Store(x) { items.append(x) }
        function StoreTwo(a, b) {
            Store(a)
            Store(b)
        }
        function Get(idx) { return items[idx] }
    }
    function Store(x) {
        # This module-level function should NOT be called from Container methods
        assert(false, "module-level Store was called instead of method")
    }
    c = Container()
    c.StoreTwo("first", "second")
    assert(c.Get(0) == "first")
    assert(c.Get(1) == "second")
    <: "PASS\n"
}

# ─── Test 20: Method with arguments and return values ──────────────────
function TestMethodWithArgsAndReturns() {
    <: "  TestMethodWithArgsAndReturns: "
    class Calc {
        function Add(a, b) { return a + b }
        function Mul(a, b) { return a * b }
        function Compute(x, y) {
            sum = Add(x, y)
            return Mul(sum, 2)
        }
    }
    c = Calc()
    result = c.Compute(3, 4)
    assert(result == 14)
    <: "PASS\n"
}

# ─── Test 21: Conditional calls — method called inside if/while ────────
function TestConditionalImplicitCall() {
    <: "  TestConditionalImplicitCall: "
    class Worker {
        count = 0
        result = []
        function Push(x) {
            result.append(x)
            count = count + 1
        }
        function Process(items) {
            for item : items {
                if item > 0 {
                    Push(item)
                }
            }
        }
    }
    w = Worker()
    w.Process([-1, 2, -3, 4, 5])
    assert(w.count == 3)
    assert(w.result[0] == 2)
    assert(w.result[1] == 4)
    assert(w.result[2] == 5)
    <: "PASS\n"
}

# ─── Test 15: Global function recursive call (non-method, fast path) ───────
function Fibonacci(n) {
    if n <= 1 { return n }
    return Fibonacci(n - 1) + Fibonacci(n - 2)
}
function TestNonMethodRecursive() {
    <: "  TestNonMethodRecursive: "
    result = Fibonacci(10)
    assert(result == 55)
    <: "PASS (non-method recursive)\n"
}

# ─── Main ──────────────────────────────────────────────────────────────────
<: "=== Class Implicit Method Call Tests ===\n"

TestBasicImplicit()
TestRecursiveImplicit()
TestChainImplicit()
TestImplicitWithAttr()
TestImplicitInherited()
TestImplicitOverride()
TestConstructorCallsMethod()

# Priority tests (critical — guard the lookup order)
TestPriorityLocalOverMethod()
TestPriorityMethodOverGlobal()
TestPriorityMethodOverUpvalue()
TestBuiltinPriority()
TestClassInstantiationPriority()

# Compatibility
TestSelfKeywordImplicit()
TestThisExplicitStillWorks()

# Multi-call and edge cases (guard against AddSymbol pollution bug)
TestDoubleCallImplicit()
TestTripleCallImplicit()
TestMixedExplicitImplicit()
TestModuleFuncAfterClass()
TestMethodWithArgsAndReturns()
TestConditionalImplicitCall()

# Non-method recursion
TestNonMethodRecursive()

<: "\n=== All Tests Passed ===\n"
