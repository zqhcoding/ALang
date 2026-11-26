# Memory Debugging Playbook

This page maps each symptom to the tool and the way to read it, for ALang's
pure-RC runtime. The instruments in invocation order: `gc.stats()` →
`gc.liveCount` → `gc.audit` / `gc.rcAudit` / `gc.retainers` → per-round
accounting via `AL_GC_STATS` → `AL_GC_WATCH` / `AL_GC_GROWTH_ALARM` /
`AL_GC_SITES` → the exit canary → the REFREC reference-balance report.
The spec contract is SPEC §17, and the mode semantics are in
`docs/agents/gc-modes.md`.

## The four symptom paths

### 1. Live objects climbing (`gc.stats()["live"]` grows, GCPAGES flat)

Objects are being retained. Escalate through these steps:

1. Call `gc.rcAudit()`, then poll `gc.result()` for the outcome. `corrupt`
   must be 0, which is a hard invariant. A non-zero value means the
   reference bookkeeping is damaged, so file a ticket immediately. The
   `unaccounted` samples list holder names found by walking references
   backwards. Those holders are the leak chain.
2. `gc.audit()` reports retained-but-unreachable objects as a histogram
   (`byType`), which identifies the class involved. Then call
   `gc.retainers(obj)` on a sampled object to list its holders: frame,
   heap, native, or upvalue.
3. Run with `AL_GC_SITES=full` plus the exit canary. The report pairs each
   leak class with its creation site (`site: file:line`).
4. The per-round deltas under `AL_GC_WATCH=ClassName` show whether the
   class grows every round (a leak) or rises and falls between rounds
   (leftovers from churn).

Reading rule: if the holders list of an unaccounted unit is empty, the
real holder is a C++ structure that none of the enumerated GC roots
covers. Before searching application code, rerun under
`AL_REF_REC=1 AL_REF_BALANCE_REPORT=1 AL_REF_BALANCE_COLD=1` and read the
node's operation history. An unpaired `+1` points at the leaking site.

### 2. Live flat, GCPAGES/slab climbing

The allocator is holding memory; no objects are leaking. `[SLABTREND]` and
`[GCPAGES]` (printed under `AL_GC_STATS=1`) attribute the growth to
specific slab buckets. Suspect how retired container buffers are handled
and how deferred-free queues are drained. Do not search for leaked
objects.

### 3. Short-process PASS blind spot (mem_suite)

The RSS slope check legitimately skips runs shorter than 2 s. The
reliable signal is the count of live objects at process exit. Each case
declares an end-live ceiling: the 4th case field in `mem_suite/run.sh`
maps to `--max-end-live`. Exceeding that ceiling is FAIL_LEAK regardless
of run length. When adding a case, measure the post-fix baseline and set
the ceiling at ~2-3x. Never leave a case without a ceiling if its
workload retains objects across iterations.

### 4. Exit leak report non-zero (`AL_GC_LEAKCANARY=1`)

`<dump dir>/alang_gc_leakcanary.log` (frozen format v1):

- `island` rows list pure reference cycles. In rc mode retaining them is
  by design. If the cycle collector is active, these rows mean the
  candidacy pass missed them.
- `danglingRoots` lists members whose reference count exceeds their
  internal edges. The holder is a C++ structure that the root enumeration
  cannot name. It is the signal of the #268 family. Each sample carries
  the holder found by the reverse walk and the creation site.
- `candidatePinned`/`birthPinned` count pins held by the collector
  itself. They are not leaks.

The fingerprint gate compares the canary output of a fixed workload, line
by line, against `tests/gc/baselines/canary_fingerprint.txt`. A
regression breaks the build before anyone reads the report.

## Full-mode A/B discipline

The full collector serves as the reference oracle. A full-mode run
reclaims everything unreachable, so to decide whether an rc/cycle-mode
retention is a real leak, run the same workload under `AL_GC_MODE=full`
and compare:

- If full mode reclaims the objects while rc/cycle mode retains them, the
  leak is genuine: the objects are held by something. The audit names
  that holder.
- If full mode also retains them, the objects are reachable. Some GC root
  holds them: check the canary's `nativeHeldReachable` bucket and the
  module-namespace attrs before calling it a leak.

Never fix a leak by weakening the full collector. The mem_suite bases its
leak verdicts on it.

## Minimization method

1. Reproduce with the smallest existing driver under `tests/gc/`. These
   drivers are assert-based. A driver respawns itself when what it needs
   to observe is on stderr or at teardown.
2. Fix the mode (`AL_GC_MODE`) and the GC threshold first. The pacing
   gate (`kMinGcIntervalMs` = 100 ms) makes short-lived child processes
   run fewer GC rounds, so add sleeps between batches to spread the
   rounds out.
3. Call `gc.rcAudit()` first; one call usually names the holder chain.
   Then read the REFREC operation history, and add backtrace
   instrumentation only if needed.
4. Fix the implementation, never the test. Land the reproduction case
   in-tree as a guard test.
