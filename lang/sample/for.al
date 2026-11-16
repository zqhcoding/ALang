#!al

# for.al - for-in iteration over a list.

function Main() {
  x = [1, 3, 5]
  for elem : x {
    print(%"{elem} ")
  }
  print("\n")
}

Main()
