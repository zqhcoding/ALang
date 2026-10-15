#!al
# Memory suite: big strings held by a long-lived GROWING container + json
# churn over the whole container each iteration (FreeLoop agent workload
# shape: conversation history + per-call request serialization).
#
# Regression target for the unbounded-growth GC defect: legitimately
# retained data at iteration k is ~85KB*k, but the pre-fix VM interned
# every json/module runtime string permanently: RSS grew ~250kB/sample
# (767MB peak at 60 iterations; std::bad_alloc at 2GB ulimit after ~200
# iterations; 13GB after 300).
#
# Iterations split half/half between a growing phase and a plateau phase
# (see the phase sizing note below the imports); 300 keeps the fixed
# binary's plateau visible inside the release-run sampling window (60
# iterations still looked "growing" to the verdict heuristic because
# legitimate container growth dominates early).
# Expected once fixed: decelerating slopes, peak well under ~350MB,
# RSS trims back down near the retained size before exit (PASS).
#
# Plateau phase: the container stops growing but
# the json churn continues over the fixed container. This isolates the
# verdict from legitimate retention growth: a fixed VM stays flat in
# phase 2 (slope ~0), while the pre-fix intern-pool leak keeps climbing
# (~250kB/sample) regardless of whether the container grows. The
# growing-container phase alone cannot discriminate cleanly because
# allocator high-water sawtooth noise is the same magnitude as the
# legitimate retention slope.
# See tests/gc/test_gc_bigstring_container_churn.al for the full
# description and the isolation matrix.

import json
import os

# Phase sizes: the growing phase is the first half, the plateau phase the
# second half. AL_MEM_SUITE_CHURN_ITERS scales the total down for slow
# binaries (the ASan build is ~40x slower on this shape - 300 iterations
# would run for over an hour); the leak verdict is scale-free (post-sweep
# live floor + ASan reports), so the reduced budget keeps the regression
# signal intact while the release run keeps the full 300.
totalIters = 300
# os.getEnv returns void when the variable is unset (SPEC os.getEnv default)
# - pass an explicit "" default so unset and empty both keep the built-in 300.
itersEnv = os.getEnv("AL_MEM_SUITE_CHURN_ITERS", "")
if itersEnv != "" {
    totalIters = int(itersEnv)
}
growIters = totalIters / 2

bigContent = ""
i = 0
while i < 1400 {
    bigContent = bigContent + %"[{i}] The quick brown fox jumps over the lazy dog. "
    i = i + 1
}

messages = [{"role": "system", "content": bigContent}]

total = 0
i = 0
while i < totalIters {
    body = json.stringify({"model": "m", "stream": false, "messages": messages})
    lenA = json.stringify({"messages": messages}).len
    lenB = json.stringify({"messages": messages}).byteLen
    parsed = json.parse(body)
    again = json.stringify(parsed)
    resp = json.parse(again)
    total = total + again.len + lenA + lenB
    # Growing phase: append big entries - the container grows while holding
    # big strings. Plateau phase: stop appending; churn only.
    if i < growIters {
        messages.append({"role": "assistant", "content": bigContent})
        messages.append({"role": "user", "content": "ok run step " + str(messages.len)})
    }
    i = i + 1
}
<: %"{total} bigstring container churn done, history={messages.len} msgs"
