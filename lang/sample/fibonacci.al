#!al

# fibonacci.al - prints Fibonacci numbers up to a count.
# Type a number at the prompt; with no input (EOF) it falls back to 10.

function Fibonacci(n) {
  if n <= 1 {
    return n
  }
  return Fibonacci(n - 1) + Fibonacci(n - 2)
}

function Main() {
  count = 10
  <: "how many? "
  line = readLine()
  if line != void {
    line = line.trim()
    if line != "" {
      count = int(line)
    }
  }

  i = 1
  while i <= count {
    <: %"{i}: {Fibonacci(i)}\n"
    i += 1
  }
}

<: "fib:\n"
Main()
<: "\n"
