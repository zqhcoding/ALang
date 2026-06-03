# Test: coroutine blocking on I/O (net not implemented — should error at import)
# Design: when net.tcp_connect blocks, coroutine yields via CoroPause
# main thread continues executing other coroutines
# I/O completion resumes the waiting coroutine

import net

function fetch_data(host) {
    conn = net.tcp_connect(host, 80)
    response = conn.read()
    return response
}

c1 = co fetch_data("example.com")
c2 = co fetch_data("other.com")

# Main thread does other work while coroutines wait on I/O
other_result = 1 + 2

# Blocking access — scheduler runs event loop until both complete
<: c1.result
<: c2.result
<: other_result