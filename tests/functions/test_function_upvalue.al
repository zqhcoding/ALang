#!al
# Test: closure and upvalue

function Counter() {
  i = 0
  return function _() {
    extern i
    i = i + 1
    return i
  }
}

num = Counter()
assert(num() == 1)
assert(num() == 2)
