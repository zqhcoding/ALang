#!al
# Memory suite: big strings held by a long-lived GROWING container + json
# churn over the whole container each iteration (FreeLoop agent workload
# shape: conversation history + per-call request serialization).
#
# Regression target for the unbounded-growth GC defect: legitimately
# retained data is ~10MB at 60 iterations, but RSS grows ~10MB/iteration
# (std::bad_alloc at 2GB ulimit after ~200 iterations; 13GB after 300).
# Expected once fixed: steady state near the retained size, slope ~0.
# See tests/gc/test_gc_bigstring_container_churn.al for the full
# description and the isolation matrix.

import json

bigContent = ""
i = 0
while i < 1400 {
    bigContent = bigContent + %"[{i}] The quick brown fox jumps over the lazy dog. "
    i = i + 1
}

messages = [{"role": "system", "content": bigContent}]

total = 0
i = 0
while i < 60 {
    body = json.stringify({"model": "m", "stream": false, "messages": messages})
    lenA = json.stringify({"messages": messages}).len
    lenB = json.stringify({"messages": messages}).byteLen
    parsed = json.parse(body)
    again = json.stringify(parsed)
    resp = json.parse(again)
    total = total + again.len + lenA + lenB
    messages.append({"role": "assistant", "content": bigContent})
    messages.append({"role": "user", "content": "ok run step " + str(messages.len)})
    i = i + 1
}
<: %"{total} bigstring container churn done, history={messages.len} msgs"
