#!al
# Go-like: blocking I/O in main coroutine
# Main code is a coroutine — time.sleep() blocks transparently
import time

<: "Sleeping..."
time.sleep(100)
<: "Done"