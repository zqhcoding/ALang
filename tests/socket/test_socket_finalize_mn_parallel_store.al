#!al
# Deadlock guard: a module-global overwrite that drops the last reference of
# a socket container used to run the native __finalize inline on the VM
# thread while the global-vars lock was held. The finalizer's attr lookup
# then took the container lock, while a parallel worker inside the
# method-dispatch path held the container lock and waited for the global-vars
# lock - the fixed order is container-then-globals, so the two threads wedged
# and the watchdog aborted the process. Native finalizers defer to the
# finalize drain in parallel mode, so the churn below must complete with all
# workers finishing.
import socket

class Pinger {
    hits = 0
    method Bump() {
        hits = hits + 1
        return hits
    }
}

target = Pinger()

function Poll(p, rounds) {
    n = 0
    while n < rounds {
        p.Bump()
        n = n + 1
    }
    return n
}

workers = []
w = 0
while w < 4 {
    workers.append(co Poll(target, 40000))
    w = w + 1
}

# Module-level store churn: each assignment drops the previous handle's last
# reference, which dispatches the native __finalize (SocketUdpFinalize).
# Port 0 binds an ephemeral port - no network peer needed.
conn = socket.udpBind("127.0.0.1", 0)
round = 0
while round < 150 {
    conn = socket.udpBind("127.0.0.1", 0)
    round = round + 1
}

i = 0
while i < 4 {
    r = workers[i].wait(30000)
    assert(workers[i].state == "done", "worker " + str(i) + " finished, state: " + workers[i].state)
    assert(r == 40000, "worker " + str(i) + " completed its rounds, got: " + str(r))
    i = i + 1
}
assert(round == 150, "churn rounds completed")
assert(target.hits > 0, "workers executed method calls on the shared object")
<: "GUARD-OK: finalize churn survived parallel workers"
