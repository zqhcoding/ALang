# VM Test Coverage Matrix

This page maps VM subsystems to their guarding tests. Every new VM feature must
register its guarding tests here, as AGENTS.md requires. Legend: ✔ means a
deterministic guard runs in the gate; ~ means the behavior is functionally
tested but not stress- or invariant-guarded; ✗ means there is no in-tree guard.

Status as of 2026-10-24. The default gate = all categories × (M:N round
+ single-worker round + stress round + GC stress round, see
tests/run.sh). Work on crash topics runs focused subsets via --only/--test.

## Scheduler / M:N runtime

| Subsystem | Guard | State |
|---|---|---|
| Channel ping-pong, waitGroup join, spawn chains | tests/coroutine/* (M:N + single-worker rounds) | ✔ |
| Stress scheduling (micro-slices, preemption) | AL_CO_SCHED_STRESS round over coroutine/socket/http/time/native_module/eventloop | ✔ |
| **GC safepoint barrier liveness** (quorum races, straggler) | test_eventloop_mn_idle_gc.al (idle-pump plus allocation storm @ threshold=1). The barrier wait is bounded: a waiter re-arrives after 250ms. | ~ (the idle-pump scenario is green. The quorum `==` race itself is not deterministically reproducible; the bounded-wait hardening covers it) |
| Yield-park freeze valve / starvation | test_co_slice_interleave plus the stress round | ~ |
| Cross-thread cancel (cancelRequested vs park publish) | test_co_cancel_* family | ~ (the cancel_contract test flaked once under load. The drift pattern is documented) |
| Main-coroutine wakeup across native parks (earlyWakes replay) | teardown-deferred wake tests (21b337e7) plus the idle-pump guard | ✔ |

## GC

| Subsystem | Guard | State |
|---|---|---|
| Mark/sweep correctness (cycles, interned, strings) | tests/gc/test_gc_* plus SPEC | ✔ |
| Big-container churn with RSS assertions (leak detection) | test_gc_bigstring_container_churn plus mem_suite entries | ~ (RSS assertions drift with machine load. The flakiness pattern is documented) |
| Sweep-live verdict / grace lockstep | gc stress round @ threshold=1/64 | ✔ |
| Deferred-destroy queue drain (EndSweep dead set) | test_gc_mn_event_bus_churn, gc stress round | ✔ |
| **Refcount balance (lost +1)** | test_gc_refbalance_churn.al. The AL_REF_BALANCE_REPORT bookkeeping invariant: hot nodes must balance. | ✔ (caught: channelSelect pin leak delta=366, hot-node delta=1; see issue 191) |
| Dead-object busts (ref and unref guards) | SLABDEAD probes in MemDebug builds, plus the crash-dump selftest | ✔ |
| Cycle collector | opt-in (default reverted to mark-sweep in 0fdc7a05) | ~ |

## Coroutine / sync primitives

| Subsystem | Guard | State |
|---|---|---|
| channel send/recv/tryRecv pair builders (GcNew allocation windows) | SlotTempRoot coverage plus test_gc_mn_channel_forin_park | ✔ |
| channelSelect commit/teardown/requeue | test_co_channel_select_* family | ✔ |
| select pin accounting (registration vs release balance) | refbalance report rows (delta=366 finding) | ✗ fix pending (tracked in issue 191) |
| mutex / waitGroup / coScope waits | tests/coroutine/mutex*, wg* | ✔ |

## Event loop / timers

| Subsystem | Guard | State |
|---|---|---|
| Blocking pump delivery (posts, timers, watchers) | tests/eventloop/ plus pty liveness tests | ✔ |
| Timer wakeup loss (stale one-shot recovery) | the kevent 250ms bound and the FireExpiredTimers sweep | ~ (the drop window is documented. No dedicated repro test exists) |
| Quiescent-pump watchdog (SPEC 13.3, all coroutines parked) | the watchdog category, plus the consumer-join deadlock caught by the idle-pump guard | ✔ |

## Module API boundary (native modules)

| Subsystem | Guard | State |
|---|---|---|
| Arg pinning / call-end cleanup | module_api tests plus the native_module category | ✔ |
| Long-lived native holds registration | audit dated 2026-10-24: atui_{text,diff,bigfile,image} all build and return in one call and store no LangSlot across calls (POD-only) | ✔ |
| Return-value transfer (Make* → VM) | ut_app / ut_event soak runs (threshold=1) | ✔ |
| pty resume context / drained buffer | pty tests | ~ (GetAttr returns strdup-owned copies, so there is no pin leak. The audit is complete) |

## Eval stack / frames / iterators

| Subsystem | Guard | State |
|---|---|---|
| SlotStack grow/move (ref-neutral) | exercised by every stress test | ✔ |
| Frame save/restore (recursive calls, savedVars) | test_co_reuse, deep-recursion tests | ~ |
| Iterator container pin (stays pinned for the for-in loop lifetime) | test_gc_iterator_container_lifetime plus for-in shapes | ✔ |
| map/filter/set callback rooting (no eval-stack parking) | refbalance churn test plus the list/dict/set SPEC | ✔ |

## Known gaps (work items tracked in issue 191)

1. channelSelect has a per-iteration pin leak (delta=366). Naming the leaking
   site requires per-node ring capture at report time.
2. Hot nodes show delta=1: one retained +1 is lost per long-lived dict/list.
   Bisect by varying the workload and comparing the lastRef/lastUnref caller
   pairs in the report.
3. The co_cancel_contract and RSS-growth results drift under parallel machine
   load. Rerun them in isolation before treating a failure as red.

## Suite Invocation Behavior (tests/run.sh / run.ps1)

- Focused runs (`--only <cats>` / `--skip <cats>` / `--test <file>`) restrict
  every round to the selection (a focused run skips the SPEC/UT/mem/cache
  sub-suites unless `--with-suites`/`--spec` is given; `--list` shows
  categories with counts; `--help` the full option list). The full suite
  (all categories, all rounds, all sub-suites) remains the gate before perf
  work lands and for the periodic clean check.
- Every invocation ends with a cross-round Final Summary: per-round
  totals/time, the aggregate failed list tagged with the failing rounds, an
  inconsistency section (failed in one round, passed in another — cache bug in
  `--double`, scheduling bug in the mode rounds) and the slowest tests. Exit
  code 1 on any failure or cross-round inconsistency.
- Suite runs are checkpointed — never lose progress on interruption: the full
  output is mirrored to `tests/.run_state/last_run.log` and every verdict is
  appended to a per-round state file (`tests/.run_state/round_<label>.state`)
  as soon as it is known. If a run is interrupted, the next invocation
  automatically resumes: tests already recorded PASS are skipped and
  everything else re-runs; run `--fresh` (ps1: `-fresh`) to discard the
  checkpoint. A round that completes with zero failures deletes its own state
  file, so a finished suite starts fresh next time. Resume-mode runs keep the
  `.alc` caches (they belong to the interrupted run's earlier rounds); do not
  clear them manually between a resumed run's rounds.
- Use a timeout to avoid infinite loops: `timeout 120 bash tests/run.sh`.
