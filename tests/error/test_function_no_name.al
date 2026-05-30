#!al
# Test: return a anonymous function

function counter() {
  i = 0
  return function() { # function id is null
    i = i + 1
    return i
  }
}

num = counter()
assert(num() == 1)
assert(num() == 2)
