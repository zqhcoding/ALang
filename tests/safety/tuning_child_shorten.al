#!al
# Child fixture: capability.shortenTimeout pulls the wall-clock deadline
# earlier (or arms a self-imposed budget when the host set none) and the
# soft delivery stays a catchable BudgetExceededError of kind "time".
import capability
import time

start = time.monotonicMs()
capability.shortenTimeout(150)
try {
  x = 0
  while true {
    x = x + 1
  }
} catch e : BudgetExceededError {
  assert(e.kind == "time", %"wrong budget kind: {e.kind}")
  elapsed = time.monotonicMs() - start
  assert(elapsed < 30000, %"shortened budget must fire promptly, took {elapsed} ms")
  print("caught kind=time")
}
print("SHORTENED")
