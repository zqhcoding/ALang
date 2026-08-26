#!al
# Go-like: multiple coroutines sleeping concurrently
import time

function Worker(id, secs) {
    time.sleep(secs)
    <: "Worker done:"
    <: id
}

co Worker(1, 0.05)
co Worker(2, 0.03)
co Worker(3, 0.01)
time.sleep(0.1)
<: "All done"
