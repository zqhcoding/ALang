# VM Test Coverage Matrix

Maps VM subsystems to their guarding tests. Every new VM feature must
register its guarding tests here (AGENTS.md rule). Legend: ✔ covered
(deterministic guard in the gate), ~ partially covered (functional but
not stress/invariant-guarded), ✗ gap (no in-tree guard).

Status as of 2026-10-24. The default gate = all categories × (M:N round
+ single-worker round + stress round + GC stress round, see
tests/run.sh); crash-topic work runs focused subsets via --only/--test.

## Scheduler / M:N runtime

| Surface | Guard | State |
|---|---|---|
| Channel ping-pong, wg join, spawn chains | tests/coroutine/* (M:N + single-worker rounds) | ✔ |
| Stress scheduling (micro-slices, preemption) | AL_CO_SCHED_STRESS round over coroutine/socket/http/time/native_module/eventloop | ✔ |
| **GC safepoint barrier liveness** (quorum races, straggler) | test_eventloop_mn_idle_gc.al (idle-pump + storm @ threshold=1); barrier wait bounded (250ms re-arrive) | ~ (the idle-pump shape is green; the quorum `==` race itself is not deterministically reproducible — covered by the bounded-wait hardening) |
| Yield-park freeze valve / starvation | test_co_slice_interleave + stress round | ~ |
| Cross-thread cancel (cancelRequested vs park publish) | test_co_cancel_* family | ~ (cancel_contract flaked once under load; drift family documented) |
| Main-coroutine wakeup across native parks (earlyWakes replay) | teardown-deferred wake tests (21b337e7) + idle-pump guard | ✔ |

## GC

| Surface | Guard | State |
|---|---|---|
| Mark/sweep correctness (cycles, interned, strings) | tests/gc/test_gc_* + SPEC | ✔ |
| Big-container churn + RSS (leak faces) | test_gc_bigstring_container_churn (+ mem_suite entries) | ~ (RSS assertions drift with machine load — documented family) |
| Sweep-live verdict / grace lockstep | gc stress round @ threshold=1/64 | ✔ |
| Deferred-destroy drain (EndSweep dead set) | test_gc_mn_event_bus_churn, gc stress | ✔ |
| **Refcount balance (lost +1)** | test_gc_refbalance_churn.al (AL_REF_BALANCE_REPORT ledger invariant: hot nodes must balance) | ✔ (caught: channelSelect pin leak delta=366, hot-node delta=1 — see ledger 191) |
| Dead-object busts (ref + unref guards) | SLABDEAD probes (MemDebug builds) + crash-dump selftest | ✔ |
| Cycle collector | opt-in (reverted to mark-sweep default; 0fdc7a05) | ~ |

## Coroutine / sync primitives

| Surface | Guard | State |
|---|---|---|
| channel send/recv/tryRecv pair builders (GcNew windows) | SlotTempRoot coverage + test_gc_mn_channel_forin_park | ✔ |
| channelSelect commit/teardown/requeue | test_co_channel_select_* family | ✔ |
| select pin accounting (registration/release balance) | refbalance report rows (delta=366 finding) | ✗ fix pending (ledger 191) |
| mutex / waitGroup / coScope waits | tests/coroutine/mutex*, wg* | ✔ |

## Event loop / timers

| Surface | Guard | State |
|---|---|---|
| Blocking pump delivery (posts, timers, watchers) | tests/eventloop/ + pty liveness tests | ✔ |
| Timer wakeup loss (stale one-shot recovery) | kevent 250ms bound + FireExpiredTimers sweep | ~ (the drop window is documented; no dedicated repro) |
| Quiescent-pump watchdog (SPEC 13.3 all-parked) | watchdog category + the idle-pump guard's consumer-join deadlock catch | ✔ |

## Module API boundary (native modules)

| Surface | Guard | State |
|---|---|---|
| Arg pinning / call-end cleanup | module_api tests + native_module category | ✔ |
| Long-lived native holds registration | audit 2026-10-24: atui_{text,diff,bigfile,image} all build-and-return + POD-only (no cross-call LangSlot storage) | ✔ |
| Return-value transfer (Make* → VM) | ut_app / ut_event soaks (threshold=1) | ✔ |
| pty resume context / drained buffer | pty tests | ~ (GetAttr strings are strdup-owned copies — no pin leak; audit done) |

## Eval stack / frames / iterators

| Surface | Guard | State |
|---|---|---|
| SlotStack grow/move (ref-neutral) | exercised by every stress test | ✔ |
| Frame save/restore (recursive calls, savedVars) | test_co_reuse, deep-recursion tests | ~ |
| Iterator container pin (for-in lifetime) | test_gc_iterator_container_lifetime + for-in shapes | ✔ |
| map/filter/set callback rooting (no eval-stack parking) | refbalance churn test + list/dict/set SPEC | ✔ |

## Known gaps (work items, ledger 191)

1. channelSelect per-iteration pin leak (delta=366) — needs per-node ring
   capture at report time to name the site.
2. Hot-node delta=1 (one lost +1 per long-lived dict/list) — bisect via
   the report's lastRef/lastUnref caller pairs with workload variants.
3. co_cancel_contract / RSS-growth drift family — flaky under parallel
   machine load; needs load-isolated reruns before treating as red.
