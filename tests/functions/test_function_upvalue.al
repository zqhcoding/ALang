#!al
# Test: closure and upvalue

function counter() {
  i = 0
  return function _() {
    i = i + 1
    return i
  }
}

num = counter()
assert(num() == 1)
assert(num() == 2)
