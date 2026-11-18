#!al
# Child fixture: an endless hot loop wrapped in a typed catch so a budgeted
# parent run can observe the soft (catchable) budget delivery.
try {
  x = 0
  while true {
    x = x + 1
  }
} catch e : BudgetExceededError {
  print(%"caught kind={e.kind}")
}
print("WRAPPED-UP")
