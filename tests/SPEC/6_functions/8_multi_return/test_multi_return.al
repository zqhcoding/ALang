// §5.4.7 多返回值

function MakePair(a, b) {
  return a, b
}

function MakeTriple(a, b, c) {
  return a, b, c
}

// 多返回值返回列表
result = MakePair(10, 20)
assert(result.len == 2)
assert(result[0] == 10)
assert(result[1] == 20)

// 三个返回值
result = MakeTriple(1, 2, 3)
assert(result.len == 3)
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)

// 与多重赋值解构配合
x, y = MakePair(30, 40)
assert(x == 30)
assert(y == 40)

// 单个 return 不受影响
function SingleReturn(x) {
  return x
}
v = SingleReturn(42)
assert(v == 42)

<: "PASS: §5.4.7 multi-return\n"
