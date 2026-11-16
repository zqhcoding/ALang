#!al

# function_recursive.al - a self-recursive function with an early return.

function Foo(x, y) {
  z = x * y
  if z > 100 {
    return z
  }
  return Foo(z, x)
}

x = 6
y = 4
<: Foo(x, y)   # 6*4=24 -> 24*6=144 > 100
<: "\n"
