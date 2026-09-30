# Minimal repro: nested result-join + a concurrent ticker (watchdog dump
# showed the stale one-shot timer at the Sleepy arm while the outer coro
# waits on inner.result and main waits on outer.result).
import time

shared = {"ticks": 0}

function Ticker(budget) {
    i = 0
    while i < budget {
        shared["ticks"] = shared["ticks"] + 1
        time.sleep(0.08)
        i = i + 1
    }
}

function Sleepy(ms) {
    time.sleep(ms / 1000.0)
    return ms
}

function Outer(ms) {
    inner = co Sleepy(ms)
    return inner.result
}

t = co Ticker(60)
i = 0
while i < 20 {
    o = co Outer(200)
    r = o.result
    if r != 200 {
        print("BAD result: " + str(r))
        exit(1)
    }
    i += 1
}
print("nested joins done, ticks=" + str(shared["ticks"]))
