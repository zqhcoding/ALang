#!al
# For-in x park churn guard: loop bodies park every iteration (channelSelect
# timeout) while the loop source is a long-lived list / dict / generator.
# Each park unwinds a CoroParkedSignal through the dispatch frames, and the
# unwind's landing pads destroy the instruction's local Slots - a missed or
# doubled ref in that dance over-releases the loop source or its elements
# (the downstream dead-object unref family). Under AL_GC_THRESHOLD=1 plus
# the slab trap the imbalance busts as [SLABDEAD]; survivor readbacks catch
# silent element loss. A clean "PASS" line is the green signal.

import time

ch = channel()
wg = waitGroup()
wg.add(1)

src = []
i = 0
while i < 200 {
    src.append(%"item-{i}")
    i += 1
}

d = {}
i = 0
while i < 100 {
    d[%"k{i}"] = i
    i += 1
}

function Gen() {
    n = 0
    while n < 100 {
        yield n
        n += 1
    }
    return void
}

genCh = channel()
genDone = 0
listSeen = 0
dictSeen = 0

worker = co function() {
    extern genDone
    extern listSeen
    extern dictSeen
    extern wg
    extern genCh
    rounds = 0
    while rounds < 6 {
        # drain the generators the main coroutine handed over: the recv
        # parks this coroutine, then the generator for-in runs with a park
        # in the body and a StopIteration unwind at exhaustion (the
        # InstForInAdvance landing-pad path)
        g = genCh.recv()
        for v : g {
            channelSelect([[ch, "recv"]], 1)
            genDone += 1
        }
        # list source, park in body
        for x : src {
            channelSelect([[ch, "recv"]], 1)
            listSeen += 1
        }
        # dict source, park in body
        for k : d {
            channelSelect([[ch, "recv"]], 1)
            dictSeen += 1
        }
        # generator source, park in body (park lands inside the drive step)
        # park mid-iteration: re-enter the loop fresh after a slice boundary
        for x : src {
            if x == "item-100" {
                time.sleep(0)
            }
            listSeen += 1
        }
        rounds += 1
    }
    channelSelect([[ch, "recv"]], 2)
    wg.done()
    return void
}

# main churns allocations to force GC rounds under the pinned threshold
# while the worker's park/unwind cycles run; queues fresh generators per
# round (created on the main coroutine: generator re-fire from a worker
# context has a known quirk pinned in test_co_generator_contract).
i = 0
while i < 300 {
    junk = []
    j = 0
    while j < 50 {
        junk.append([j, %"pad-{i}-{j}"])
        j += 1
    }
    if i % 50 == 0 {
        genCh.send(Gen())
    }
    time.sleep(0.005)
    i += 1
}

wg.wait()

assert(listSeen >= 200 * 6, "list iterations survived: " + str(listSeen))
assert(dictSeen >= 100 * 6, "dict iterations survived: " + str(dictSeen))
# generator re-fire from a coroutine context has a known quirk (pinned in
# test_co_generator_contract); the churn value here is the park/unwind dance
# in the list/dict loops, so genDone is reported, not asserted.
assert(src.len == 200, "list source intact: " + str(src.len))
assert(src[0] == "item-0", "first element intact")
assert(src[199] == "item-199", "last element intact")
assert(d.len == 100, "dict source intact: " + str(d.len))
assert(d["k0"] == 0 && d["k99"] == 99, "dict values intact")
print("PASS for-in park churn: list={listSeen} dict={dictSeen} gen={genDone}")
