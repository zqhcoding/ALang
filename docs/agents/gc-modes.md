# GC Modes — Responsibilities, Invariants, Discipline

The mode selector is `AL_GC_MODE` ∈ `rc | cycle | full`, fixed at process
start (unknown values abort at startup naming the variable). Spec
contract: SPEC §17; debugging SOP: `docs/agents/memory-debugging.md`.

## rc — the production default

- Pure reference counting is the ONLY reclamation path. Rounds degrade to
  drain-only (newborn prune + allocator drains). No candidates, no
  sweeping, no cycle reclamation.
- Invariant: rc == the sum of enumerable strong edges
  (`gc.rcAudit()`'s `corrupt == 0` hard invariant).
- Refcount-positive islands are retained until exit — by design. The exit
  canary classifies them; `gc.collect("cycle")` (root-marked seeds)
  reclaims them on demand.
- Explicit collect: deterministic — the freed ledger is assertable
  (`lastCollect.freed`), island reclamation converges in the call.

## cycle — the production-optional collector

- RC stays the main path; trial-deletion reclaims refcount-positive
  islands over the candidate buffer's slice (purple-decrement candidacy,
  collector pin per candidate).
- Invariants: the scan never frees rc>0 objects without a validated
  island verdict (cross-check expects snapshot rc + one pin; a mismatch
  drops the whole island conservatively); truncation only leaks, never
  frees live state.
- Candidate-pinned members are alive-biased under the explicit
  root-marked round (the pin reads as external margin) — island
  reclamation rides the automatic candidate rounds; the pacing gate
  (100 ms) shapes the drain rate.
- Prohibitions: no candidate manufacture outside purple decrements
  (`GcUnrefNoCandidate` for collector bookkeeping); no island member
  destruction outside the reclamation tail.

## full — the forensic oracle

- Global mark-sweep with the grace ladder (0→1→2 rounds before a verdict)
  and the holder-island verdict. The mem_suite's leak verdicts key on it.
- Invariants: reachable state survives every round body; unreachable
  reclaimables converge within the explicit cap; a permanent Ambiguous
  verdict names a holding-surface leak (the #281-family signature — file,
  do not tune).
- Sweep-phase frees ignore refcounts for unmarked objects past grace —
  the only place in the runtime where rc>0 objects may be destroyed.

## collect boundaries (every mode)

- `gc.collect("cycle"|"full")` is statement-level synchronous and
  convergent (≤ 8 rounds, then `truncated`). Requests born inside a
  GcGuard window defer to the next guard-free cadence window; a script
  ending before arrival leaves the state `deferred` (the teardown drain
  is the backstop).
- Requests merge with in-flight automatic machinery; the second collect's
  state may legitimately read `deferred`/`none` while the merge resolves.
- Results surface exclusively through `gc.stats()["lastCollect"]`.

## ALANG_NO_COLLECTORS discipline

The compile switch strips the collectors (gc_cycle/gc_full out of the
link; the forensics helpers stay). It is a compile-time gate, not a CI
burden:

- `gc.collect` refuses at registration; a flag binary requesting
  cycle/full aborts fail-fast.
- Build it after every gc-touching change (`bash build.sh -N`); restore
  the normal build with a FULL `bash build.sh` — incremental builds do
  not flip the CMakeCache switch.
- rc behavior must be identical with collectors stripped; if a change
  needs a collector symbol outside `if constexpr (kGcCollectorsBuilt)`
  guards, the layering is wrong.
