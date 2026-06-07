// Test: HTTP GET — graceful failure when no server running (net.httpGet)
import net
s = net.httpGet("http://127.0.0.1:18997/")
<: type(s).name
