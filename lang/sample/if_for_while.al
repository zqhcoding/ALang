#!al

# if_for_while.al - conditionals, loops, and early return together.

function Main() {
  x = [1, 3, 5, 7, 9]
  if x.empty() {
    return
  }

  for elem : x {
    if elem > 3 {
      print(%"{elem} ")
    }
  }
  print("\n")

  # Nested loops with break and continue.
  count = 0
  for a : x {
    for b : x {
      if b < a {
        continue
      }
      count += 1
      if count > 6 {
        break
      }
    }
  }
  <: %"counted {count} pairs\n"
}

Main()
