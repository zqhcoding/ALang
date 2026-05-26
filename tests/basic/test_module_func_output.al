# Test: Module-level function call output (bug: <: func_call() at module scope suppressed output)
function add(a, b) {
    return a + b
}

result1 = add(3, 4)
<: result1 <: '\n'
assert(result1 == 7)

function fibonacci(n) {
    if n <= 1 {
        return n
    }
    return fibonacci(n - 1) + fibonacci(n - 2)
}

result2 = fibonacci(10)
<: result2 <: '\n'
assert(result2 == 55)

function multiply(x, y) {
    return x * y
}

result = multiply(6, 7)
<: result <: '\n'
assert(result == 42)