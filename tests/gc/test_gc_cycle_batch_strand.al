#!al
# Guard (cycle-mode batch strand, wrapper plus raw data-child layout): a
# list literal builds an Object wrapper plus a raw List data child. When the
# wrapper dies its child release is deferred, and if the child's rc reaches
# zero inside a sweep window its destroy lands in EndSweep's deferred-destroy
# drain. A drain that trusted a stale freed-members set dropped that destroy
# permanently: the child kept holding every element unit, each ring it
# referenced kept one real external edge, whole batches survived to process
# exit, and explicit collect could not reclaim them. The guard replays the
# shape - batches of closure-ring holders dropped, weakrefs sampled per
# batch, one explicit cycle collect per batch - and asserts every sampled
# ring dies inside its own batch.
import gc
import os
import sys

childMode = os.getEnv("AL_GC_STRAND_CHILD", "") == "1"

function MakeClosureCycle() {
    box = [0]
    box.append(function() { return len(box) })
    return box
}

function Churn(n) {
    k = 0
    while k < n {
        t = {"a": k}
        k += 1
    }
}

if childMode {
    batch = 0
    aliveSeen = 0
    while batch < 4 {
        kept = []
        ws = []
        i = 0
        while i < 1500 {
            b = MakeClosureCycle()
            kept.append(b)
            if i % 250 == 0 { ws.append(weakref(b)) }
            i += 1
        }
        b = void
        Churn(12000)
        kept = void
        r = 0
        while r < 5 {
            Churn(12000)
            r += 1
        }
        # The kept list's raw data child releases through the deferred
        # pipeline: a collect can return while the ring's last external unit
        # is still in flight, so sample, then settle with churn plus more
        # collects until the sample reaches zero. A permanent strand stays
        # alive across every settle round; the in-flight window does not.
        s = 0
        alive = -1
        while s < 6 {
            gc.collect("cycle")
            c = 0
            j = 0
            while j < len(ws) {
                o = ws[j].get()
                if o != void { c += 1 }
                j += 1
            }
            o = void
            alive = c
            if c == 0 { break }
            k = 0
            while k < 3 {
                Churn(12000)
                k += 1
            }
            s += 1
        }
        <: "STRAND-BATCH " + str(batch) + " aliveAfterSettle=" + str(alive) + "\n"
        if alive != 0 { aliveSeen += alive }
        batch += 1
    }
    if aliveSeen != 0 {
        assert(false, %"sampled rings survived every settle round: aliveSeen={aliveSeen}")
    }
    <: "PASS gc/cycle batch strand\n"
} else {
    os.setEnv("AL_VM_WATCHDOG", "off")
    os.setEnv("AL_GC_MODE", "cycle")
    os.setEnv("AL_GC_THRESHOLD", "5000")
    os.setEnv("AL_GC_STRAND_CHILD", "1")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/cycle batch strand"), %"child did not pass:\n{text}")
    print("cycle-mode batch strand guard complete")
}
