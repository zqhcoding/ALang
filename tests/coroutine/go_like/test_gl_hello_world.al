#!al
# Go-like: co fn() starts a coroutine, like go fn()
# Main code runs as a coroutine — no special setup needed

function SayHello() {
    return "Hello from co"
}

c = co SayHello()
<: c.result