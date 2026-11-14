# Memory Debugging Playbook

Symptom → tool → reading SOP for ALang's pure-RC runtime. The instrument
layer (in invocation order): `gc.stats()` → `gc.liveCount` → `gc.audit` /
`gc.rcAudit` / `gc.retainers` → `AL_GC_STATS` round accounting →
`AL_GC_WATCH` / `AL_GC_GROWTH_ALARM` / `AL_GC_SITES` → exit canary →
REFREC balance ledger. Spec contract: SPEC §17; mode semantics:
`docs/agents/gc-modes.md`.

## The four symptom paths

### 1. Live objects climbing (`gc.stats()["live"]` grows, GCPAGES flat)

Real object retention. Escalate:

1. `gc.rcAudit()` — poll `gc.result()`; `corrupt` must be 0 (hard
   invariant; non-zero = bookkeeping damage, file a ticket immediately).
   `unaccounted` samples carry reverse-walk holder names — the holders ARE
   the leak chain.
2. `gc.audit()` — the unreachable-retained histogram (`byType`) names the
   class shape; `gc.retainers(obj)` on a sampled object names its holders
   (frame/heap/native/upvalue).
3. `AL_GC_SITES=full` + exit canary — the report pairs each leak class
   with its creation site (`site: file:line`).
4. `AL_GC_WATCH=ClassName` — per-round deltas tell whether the class
   grows every round (leak) or breathes (churn residue).

Reading rule: an unaccounted unit whose holders list is EMPTY names a
C++ surface outside every enumerated root — before hunting code, rerun
under `AL_REF_REC=1 AL_REF_BALANCE_REPORT=1 AL_REF_BALANCE_COLD=1` and
read the node's op history (the unpaired `+1` names the leaking site).

### 2. Live flat, GCPAGES/slab climbing

Allocator residency, not object leaks. `[SLABTREND]`/`[GCPAGES]` (under
`AL_GC_STATS=1`) attribute the growth to slab buckets; suspect container
buffer retirement patterns and deferred-free drains. Do not hunt objects.

### 3. Short-process PASS blind spot (mem_suite)

RSS slope judgment legitimately skips spans < 2 s. The honest signal is
the end-state live census: cases declare an end-live ceiling
(`mem_suite/run.sh` 4th case field → `--max-end-live`); a breach is
FAIL_LEAK regardless of span. When adding a case, measure the post-fix
baseline and set the ceiling at ~2-3x — never leave a case without a
ceiling if its shape retains objects across iterations.

### 4. Exit leak report non-zero (`AL_GC_LEAKCANARY=1`)

`<dump dir>/alang_gc_leakcanary.log` (frozen format v1):

- `island` rows — pure cycle islands (rc mode retains them by design;
  under the cycle collector they mean candidacy missed them).
- `danglingRoots` — members whose rc exceeds internal edges: the
  non-enumerable C++ holder (the #268-family signal). Each sample carries
  reverse-holder naming and the creation site.
- `candidatePinned`/`birthPinned` — collector-owned pins; not leaks.

The fingerprint gate (`tests/gc/baselines/canary_fingerprint.txt`)
line-diffs a fixed workload — a regression breaks the build before a
human reads the report.

## Full-mode A/B discipline

The full collector is the oracle: a full-mode run reclaims everything
unreachable, so an rc/cycle retention face is A/B-determined by running
the same workload under `AL_GC_MODE=full`:

- Full reclaims + rc retains → a genuine holding-surface leak (the audit
  names the holder).
- Full ALSO retains → the object is reachable (a root surface holds it:
  check the canary's `nativeHeldReachable` bucket and module-namespace
  attrs before calling it a leak).

Never fix a leak by weakening the full-mode oracle; the mem_suite keys
its leak verdicts on it.

## Minimization method

1. Reproduce with the smallest in-tree driver (`tests/gc/`, assert-based,
   self-respawn when the observation surface is stderr/teardown).
2. Pin the mode (`AL_GC_MODE`) and the threshold; the pacing gate
   (`kMinGcIntervalMs` = 100 ms) means short children fire fewer rounds —
   sleep between batches to spread them.
3. `gc.rcAudit()` first (one call usually names the chain), REFREC
   history second, backtrace instruments third.
4. Fix the implementation, never the test; land the repro as a guard.
