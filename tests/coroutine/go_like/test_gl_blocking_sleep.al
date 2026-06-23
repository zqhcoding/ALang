#!al
# Go-like: blocking I/O in main coroutine
# Main code is a coroutine — net.sleep() blocks transparently
import net

<: "Sleeping..."
net.sleep(100)
<: "Done"