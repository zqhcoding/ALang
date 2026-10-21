# RC-accounting soak for the M:N event-pump shape: long-lived shared
# objects cross channel handoffs (send/recv/tryRecv rendezvous +
# buffered) while handler coros mutate their attrs, for-in shared
# lists and subscript-load/store them. Mirrors the field crash mix
# (HandleChannelMethod + InstStoreAttrImm + InstForInAdvance +
# allocator<Slot>::destroy churn on the same node).
#
# Expected: completes with PASS on every run; the slab dead-unref
# detector must never fire (a premature RC free under a live holder
# aborts with [SLABDEAD] instead).

import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

bus = channel(8)
ack = channel(256)
stats = {"sent": 0, "got": 0, "acked": 0}

# Long-lived shared state: the same node instances churn for the whole
# run (the field victim was one node flowing for minutes).
layers = []
li = 0
while li < 4 {
    widgets = []
    wi = 0
    while wi < 6 {
        widgets.append({"id": li * 100 + wi, "tag": %"/w-{li}-{wi}", "hits": 0, "extra": void})
        wi += 1
    }
    layers.append({"name": %"/layer-{li}", "widgets": widgets, "dirty": 0})
    li += 1
}

current = {"event": void, "seq": -1, "last": ""}

function MakeEvent(seq) {
    # InstNewObject + BinaryAdd churn: a fresh envelope over shared nodes.
    return {"kind": %"evt-{seq % 7}", "seq": seq, "layer": layers[seq % 4],
            "widget": layers[seq % 4]["widgets"][seq % 6], "refs": layers}
}

function Producer(n) {
    i = 0
    while i < n {
        bus.send(MakeEvent(i))
        stats["sent"] += 1
        while true {
            r = channelSelect([[ack, "recv"]], 0)
            if r[0] != 0 {
                break
            }
            stats["acked"] += 1
        }
        i += 1
    }
    return n
}

function Handler(id, n) {
    i = 0
    while i < n {
        r = channelSelect([[bus, "recv"]], 20)
        if r[0] == 0 {
            ev = r[1]
            stats["got"] += 1
            # Attr churn on the shared nodes (InstStoreAttrImm path).
            ev["widget"]["hits"] += 1
            ev["layer"]["dirty"] += 1
            current["event"] = ev
            current["seq"] = ev["seq"]
            current["last"] = ev["widget"]["tag"]
            # for-in over the shared list while other handlers mutate it
            # (InstForInAdvance path); subscript store interleaves.
            for w : ev["layer"]["widgets"] {
                if (w["id"] + i) % 11 == 0 {
                    w["extra"] = %"/x-{id}-{i}"
                } else {
                    w["extra"] = void
                }
            }
            ack.send(id)
        }
        i += 1
    }
    return id
}

function Mutator(n) {
    # Concurrent structural churn on the shared lists: append/clear/re-set
    # while handlers for-in the same lists (allocator<Slot>::destroy path).
    i = 0
    while i < n {
        layer = layers[i % 4]
        ws = layer["widgets"]
        ws.append({"id": 9000 + i, "tag": %"/m-{i}", "hits": 0, "extra": void})
        layer["widgets"] = ws
        i += 1
    }
    return n
}

hn = 3
pn = 500
mn = 500
if singleWorker {
    pn = 400
    mn = 400
}

producers = []
pi = 0
while pi < 2 {
    producers.append(co Producer(pn))
    pi += 1
}
handlers = []
hi = 0
while hi < hn {
    handlers.append(co Handler(hi, 800))
    hi += 1
}
mut = co Mutator(mn)

for h : handlers {
    h.wait(120000)
}
for p : producers {
    p.wait(120000)
}
mut.wait(120000)

# Final consistency: shared nodes still intact and addressable.
total = 0
for layer : layers {
    for w : layer["widgets"] {
        total += w["hits"]
        if w["tag"][0] != '/' {
            assert(false, "widget tag corrupted")
        }
    }
}
println("stats " + str(stats) + " hits=" + str(total))
assert(stats["got"] > 100, "handler made no progress")
<: "PASS channel/rc object churn soak"
