#!al
try {
  x = 0
  while true {
    x = x + 1
  }
} catch e : BudgetExceededError {
  print(%"caught kind={e.kind}")
}
print("WRAPPED-UP")
