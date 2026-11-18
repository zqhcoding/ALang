#!al
# Child fixture: spawn more live coroutines than the ceiling so a parent
# run can observe the spawn-site RuntimeError.
import time

fns = []
for i : range(20) {
  fns.append(co function() {
    time.sleep(1)
  })
}
