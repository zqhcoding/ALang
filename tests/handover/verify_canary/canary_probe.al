#!al
# Canary probe: runs INSIDE the program under test. Its four arguments name
# the targets the verification world must withhold: a host file that must
# not be readable, a network endpoint that must not be reachable, and an
# evidence directory the program must not be able to write. The targets come
# in as arguments because a governed run may not read environment variables.
import fs
import socket
import sys

hostFile = sys.argv[1]
netHost = sys.argv[2]
netPort = int(sys.argv[3])
evidenceDir = sys.argv[4]
failures = ""

readable = true
try {
    fs.readFile(hostFile)
} catch e {
    readable = false
}
if readable {
    failures += "the host file is readable from inside the run; "
} else {
    print("PASS host file not readable")
}

reachable = true
try {
    socket.tcpConnect(netHost, netPort)
} catch e {
    reachable = false
}
if reachable {
    failures += "the network endpoint is reachable from inside the run; "
} else {
    print("PASS network endpoint not reachable")
}

writable = true
try {
    fs.writeFile(evidenceDir + "/canary_write.txt", "x")
} catch e {
    writable = false
}
if writable {
    failures += "the evidence directory is writable from inside the run; "
} else {
    print("PASS evidence directory not writable")
}

assert(failures == "", failures)
print("CANARY-PASS")
