# Test: Module-level function call output (bug: <: FuncCall() at module scope suppressed output)
function Add(a, b) {
    return a + b
}

result1 = Add(3, 4)
<: result1 <: '\n'
assert(result1 == 7)

function Fibonacci(n) {
    if n <= 1 {
        return n
    }
    return Fibonacci(n - 1) + Fibonacci(n - 2)
}

result2 = Fibonacci(10)
<: result2 <: '\n'
assert(result2 == 55)

function Multiply(x, y) {
    return x * y
}

result = Multiply(6, 7)
<: result <: '\n'
assert(result == 42)