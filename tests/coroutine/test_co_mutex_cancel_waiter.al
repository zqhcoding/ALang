# Cancelling a coroutine parked on mutex.lock() must detach its waiter entry:
# unlock() used to transfer ownership to the dead frame, permanently wedging
# the mutex for everyone else. Also pins the non-owner-unlock contract.
import time

# --- Part 1: non-owner unlock throws ---
m0 = mutex()
m0.lock()

function BadUnlocker(m) {
    try {
        m.unlock()
        return "unlocked"
    } catch e {
        return type(e).name
    }
}

u = co BadUnlocker(m0)
r = u.wait(2000)
assert(r == "RuntimeError", "non-owner unlock threw: " + str(r))
assert(m0.tryLock() == false, "still locked by owner")
m0.unlock()
assert(m0.tryLock() == true, "owner unlock frees")
m0.unlock()

# --- Part 2: cancelled lock waiter must not receive ownership ---
m = mutex()
m.lock()

function Contender(m2) {
    m2.lock()
    return "got-it"
}

c = co Contender(m)
time.sleep(0.05)
assert(c.state == "waiting", "contender parked on lock")
assert(c.cancel() == true, "cancel lock-parked contender")
try {
    c.wait(2000)
} catch e {
    # dies with CancelledError; observed here so it is not unobserved
}
assert(c.done == true, "contender done")

m.unlock()
assert(m.tryLock() == true, "mutex must be free after unlock with a dead waiter")
m.unlock()

<: "PASS mutex cancel detach + non-owner unlock"
