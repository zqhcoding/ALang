# Test: Module-level function call output (bug: <: func_call() at module scope suppressed output)
function add(a, b) {
    return a + b
}

<: add(3, 4) <: '\n'

function fibonacci(n) {
    if n <= 1 {
        return n
    }
    return fibonacci(n - 1) + fibonacci(n - 2)
}

<: fibonacci(10) <: '\n'

function multiply(x, y) {
    return x * y
}

result = multiply(6, 7)
<: result <: '\n'