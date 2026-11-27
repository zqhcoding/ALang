#!al
# Audit-side GC test: big strings held by a LONG-LIVED GROWING container,
# combined with per-iteration json.stringify/json.parse churn over the whole
# container. This is the FreeLoop agent workload shape (conversation history
# array + per-LLM-call request serialization) that reproduced a real-world
# OOM (RSS growing unbounded, 13GB in ~5 minutes, process killed by the
# kernel OOM killer).
#
# MINIMAL TRIGGER (all three required; each alone is stable):
#   1. a long-lived array that GROWS by appending large strings (84KB),
#   2. per-iteration json.stringify + json.parse churn over the array,
#   3. churn temporaries dropped every iteration (garbage).
#
# Isolation matrix (2026-09-05, ulimit -v 2GB):
#   json churn + FIXED-size big array        -> PASS (stable)
#   big appends only, no churn               -> PASS (stable)
#   json churn + growing SMALL-element array -> PASS (stable)
#   json churn + growing BIG-element array   -> LEAK (std::bad_alloc at 2GB)
#
# Observed: RSS grows ~10MB+/iteration (60x the legitimately retained data),
# e.g. 200 iterations retain ~34MB but exceed 2GB; 300 iterations reach 13GB.
# Expected: RC/GC reclaims the per-iteration churn; RSS stays at the
# retained-history size (~10MB for 60 iterations) with slope ~0.
#
# This file asserts FUNCTIONAL correctness of the workload. The memory
# verdict is enforced by tests/gc/mem_suite entry "bigstring_container_churn"
# (src/mem_gc_bigstring_container_churn.al), which FAIL_LEAKs while the VM
# leak exists.

import json

bigContent = ""
i = 0
while i < 1700 {
    bigContent = bigContent + %"[{i}] The quick brown fox jumps over the lazy dog. "
    i = i + 1
}
assert(bigContent.len > 80000, "big string should be ~84KB")

messages = [{"role": "system", "content": bigContent}]

total = 0
i = 0
while i < 60 {
    body = json.stringify({"model": "m", "stream": false, "messages": messages})
    parsed = json.parse(body)
    again = json.stringify(parsed)
    resp = json.parse(again)
    # Functional checks on the churned data every iteration.
    assert(type(resp).name == "dict", "parse(stringify(x)) must round-trip")
    assert(resp["messages"].len == messages.len, "round-trip must preserve history length")
    total = total + again.len
    # Append big entries: the container grows while holding big strings.
    messages.append({"role": "assistant", "content": bigContent})
    messages.append({"role": "user", "content": "ok run step " + str(messages.len)})
    i = i + 1
}

assert(messages.len == 121, "history must have 1 + 60*2 messages")
assert(total > 0, "workload must produce output")
<: "bigstring container churn test passed"
