# Test: net.sleep basic (coroutine sleep)
import net
function sleeper() {
    net.sleep(100)
    <: "woke up"
}
co sleeper()