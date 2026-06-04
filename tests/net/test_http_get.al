// Test: HTTP GET — graceful failure when no server running
import net
s = net.http_get("http://127.0.0.1:18997/")
<: type(s).name
