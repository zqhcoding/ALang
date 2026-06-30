# Test: coroutine yield/resume via net.sleep
import time
function sleeper() {
    time.sleep(10)
}
c = co sleeper()
<: c.result
