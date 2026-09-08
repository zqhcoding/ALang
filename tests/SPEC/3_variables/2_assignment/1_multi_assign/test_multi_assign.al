// §3.2.1 多重赋值（解构）

// 从函数返回值解构
function MakePair(a, b) {
  return a, b
}
a, b = MakePair(10, 20)
assert(a == 10)
assert(b == 20)

// 从已有列表解构
c = [1, 2, 3, 4, 5]
x, y = c
assert(x == 1)
assert(y == 2)

// 左侧变量少于右侧列表元素
m, n = [10, 20, 30, 40]
assert(m == 10)
assert(n == 20)

// 带类型注解
p : int, q : int = MakePair(5, 6)
assert(p == 5)
assert(q == 6)

<: "PASS: §3.2.1 multi-assign\n"
