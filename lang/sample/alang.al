#!al

# alang.al - a quick tour of ALang syntax: functions, control flow,
# classes with inheritance, and formatted output.

function PrintBanner(tag, times) {
  for _ : range(times) {
    if times % 2 == 0 {
      print(%"[{tag}] Hello, World.\n")
    } else {
      print(%"[{tag}] Hello, ALang.\n")
    }
  }
}

class Animal {
  kind = "generic"

  function Speak() {
    return %"A {this.kind} makes a sound."
  }
}

class Dog(Animal) {
  kind = "dog"

  function Speak() {
    return "Woof!"
  }
}

function SumUpTo(limit) {
  total = 0
  i = 1
  while i <= limit {
    total += i
    i += 1
  }
  return total
}

function Main() {
  PrintBanner("demo", 2)

  <: Animal().Speak() + "\n"
  <: Dog().Speak() + "\n"

  <: %"sum 1..10 = {SumUpTo(10)}\n"

  nums = [1, 2, 3, 4, 5]
  evens = []
  for n : nums {
    if n % 2 == 0 {
      evens.append(n)
    }
  }
  <: %"nums = {nums}, evens = {evens}\n"
}

Main()
