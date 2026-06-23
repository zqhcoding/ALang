#!al
# Go-like: multiple coroutines sleeping concurrently
import net

function Worker(id, ms) {
    net.sleep(ms)
    <: "Worker done:"
    <: id
}

co Worker(1, 50)
co Worker(2, 30)
co Worker(3, 10)
net.sleep(100)
<: "All done"