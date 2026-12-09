#!al
# os.kill edge scenarios: the negative-pid ValueError (process-group
# addressing is refused), existence probes via signal 0, ESRCH for a dead
# pid, and a real SIGTERM delivery to a spawned child surface as exit code
# 128+15 in wait(). POSIX only: kill and the sleep child are POSIX shapes.
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: os.kill edges are POSIX-only; run on a POSIX host\n"
    exit(0)
}

# 1) Negative pid other than -1 is a ValueError (it would address a process
#    group); -1 is accepted by the API surface (broadcast semantics belong
#    to the spawn capability gate) but is NOT sent here.
threw = false
try {
  os.kill(-7, 0)
} catch e : ValueError {
  threw = true
}
assert(threw, "kill with a negative pid must throw ValueError")

# 2) Signal 0 probes existence: self exists, a huge pid does not.
os.kill(os.pid(), 0)
threw = false
try {
  os.kill(999999, 0)
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "kill on a nonexistent pid must throw FileNotFoundError")

# 3) Real delivery: spawn a sleeping child, SIGTERM it, wait() reports
#    128 + SIGTERM(15).
p = os.spawn(["sleep", "30"])
pid = p.pid()
assert(pid > 0, "spawn must report a child pid")
os.kill(pid, 15)
code = p.wait()
assert(code == 143, %"SIGTERM delivery must surface as 128+15 in wait(), got: {code}")
assert(p.exited(), "the child must be reaped after wait()")

# 4) Delivering to the reaped pid reports ESRCH as FileNotFoundError.
threw = false
try {
  os.kill(pid, 0)
} catch e : FileNotFoundError {
  threw = true
}
assert(threw, "signaling a reaped pid must throw FileNotFoundError")

<: "PASS: os kill edges"
