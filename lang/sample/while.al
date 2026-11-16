#!al

# while.al - index-based traversal with a while loop.

function Main() {
  x = [1, 3, 5]
  i = 0
  while i < x.len {
    print(%"x[{i}] = {x[i]}\n")
    i += 1
  }
}

Main()
