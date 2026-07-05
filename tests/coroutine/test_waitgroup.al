#!al
# Test WaitGroup: coroutine synchronization primitive

function Worker(n, wg) {
  i = 0
  while i < n {
    if i % 20 == 0 { yield }
    i = i + 1
  }
  wg.done()
}

# Basic: single worker
wg = waitGroup()
wg.add(1)
co Worker(100, wg)
wg.wait()
<: "single done"

# Multiple workers
wg2 = waitGroup()
wg2.add(3)
co Worker(50, wg2)
co Worker(100, wg2)
co Worker(150, wg2)
wg2.wait()
<: "multi done"

# Add after start
wg3 = waitGroup()
wg3.add(1)
co Worker(30, wg3)
# add another worker while first is running
wg3.add(1)
co Worker(40, wg3)
wg3.wait()
<: "add after start done"

# Immediate completion (counter starts at 0)
wg4 = waitGroup()
# wait with no pending work should return immediately
wg4.wait()
<: "immediate done"

<: "all waitGroup tests passed"
