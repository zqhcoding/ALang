# Benchmark: Recursion (fibonacci n=30)
function fibonacci(n) {
    if n <= 1 {
        return n
    }
    return fibonacci(n - 1) + fibonacci(n - 2)
}

function main() {
    <: fibonacci(30)
}
main()