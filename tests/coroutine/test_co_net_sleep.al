# Test: coroutine yield/resume via net.sleep
import net
function sleeper() {
    net.sleep(10)
}
c = co sleeper()
<: c.result
