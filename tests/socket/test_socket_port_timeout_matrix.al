#!al
# Guard: socket validation and timeout contracts. Port validation accepts
# the 65535 boundary and rejects 65536 and wider values before any syscall
# (bind forms allow the ephemeral port 0 and reject 65536), and tcpRecvBytes
# raises its own TimeoutError when no data arrives inside the window.
import socket
import sys
import time
import os

failures = ""
base = 19750 + int(os.pid() % 40)

# Arm 1: dial-side port boundaries.
raised = ""
try {
    socket.tcpConnect("127.0.0.1", 65536, 0.3)
    raised = "no-throw"
} catch e : TypeError {
    raised = "TypeError"
} catch e {
    raised = type(e).name
}
if raised != "TypeError" {
    failures += "tcpConnect(65536) must raise TypeError; got: " + raised + "; "
}
raised = ""
try {
    socket.tcpConnect("127.0.0.1", 2147483648, 0.3)
    raised = "no-throw"
} catch e : TypeError {
    raised = "TypeError"
} catch e {
    raised = type(e).name
}
if raised != "TypeError" {
    failures += "tcpConnect(huge) must raise TypeError; got: " + raised + "; "
}
raised = ""
try {
    socket.tcpConnect("127.0.0.1", 65535, 0.3)
    raised = "no-throw"
} catch e : ConnectionRefusedError {
    raised = "refused"
} catch e {
    raised = type(e).name
}
# POSIX: a closed loopback port refuses promptly. Windows: the stack (or a
# local firewall) may drop the SYN instead, which surfaces as the budget's
# TimeoutError - both prove the value passed validation and the kernel ran.
if raised != "refused" && !(sys.platform == "windows" && raised == "TimeoutError") {
    failures += "tcpConnect(65535) must pass validation and reach the kernel; got: " + raised + "; "
}

# Arm 2: bind-side port boundaries.
raised = ""
try {
    socket.tcpListen("127.0.0.1", 65536, true)
    raised = "no-throw"
} catch e : TypeError {
    raised = "TypeError"
} catch e {
    raised = type(e).name
}
if raised != "TypeError" {
    failures += "tcpListen(65536) must raise TypeError; got: " + raised + "; "
}
listener0 = void
try {
    listener0 = socket.tcpListen("127.0.0.1", 0, true)
} catch e {
    failures += "tcpListen(0) must bind an ephemeral port; threw: " + str(e) + "; "
}
if listener0 != void {
    socket.udpClose(listener0)
}
raised = ""
try {
    socket.udpBind("127.0.0.1", 65536)
    raised = "no-throw"
} catch e : TypeError {
    raised = "TypeError"
} catch e {
    raised = type(e).name
}
if raised != "TypeError" {
    failures += "udpBind(65536) must raise TypeError; got: " + raised + "; "
}
raised = ""
try {
    socket.udpBind("127.0.0.1", 0)
    raised = "bound"
} catch e {
    raised = type(e).name
}
if raised != "bound" {
    failures += "udpBind(0) must bind; got: " + raised + "; "
}

# Arm 3: tcpRecvBytes raises its own timeout error.
srv2 = socket.tcpListen("127.0.0.1", base + 1, true)
conn = socket.tcpConnect("127.0.0.1", base + 1, 2)
time.sleep(0.2)
serverConn = socket.tcpAccept(srv2, 2)
raised = false
try {
    socket.tcpRecvBytes(conn, 4096, 0.3)
} catch e : TimeoutError {
    raised = str(e).contains("tcpRecvBytes timed out")
} catch e {
    failures += "tcpRecvBytes timeout threw the wrong type; "
}
if !raised {
    failures += "tcpRecvBytes timeout must raise its TimeoutError; "
}
socket.tcpClose(conn)
socket.tcpClose(serverConn)
socket.udpClose(srv2)


assert(failures == "", failures)
<: "test_socket_port_timeout_matrix: PASS"
