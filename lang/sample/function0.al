#!al

# function0.al - default parameter values and bare blocks.

function Foo(x, y, z=0) {
  {
    z = z + 1
  }
  return (x - y) * z
}

x = 6
y = 4
z = 2
<: Foo(x, y, z)   # z defaults to 0, then the block bumps it to 1
<: "\n"
