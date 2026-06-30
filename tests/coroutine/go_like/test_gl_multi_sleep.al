#!al
# Go-like: multiple coroutines sleeping concurrently
import time

function Worker(id, ms) {
    time.sleep(ms)
    <: "Worker done:"
    <: id
}

co Worker(1, 50)
co Worker(2, 30)
co Worker(3, 10)
time.sleep(100)
<: "All done"