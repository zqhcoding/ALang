# GC Modes: Responsibilities, Invariants, and Working Discipline

The mode selector is `AL_GC_MODE` ∈ `rc | cycle | full`, fixed at process
start. An unknown value aborts at startup and names the variable. The spec
contract is SPEC §17; the debugging procedure is
`docs/agents/memory-debugging.md`.

## The closure root rule (every mode)

A closure is C++ refcounted memory (`CallableExt`), not a slab object, and
its captured values live in C++ upvalue objects. The root rule: a captured
value is a GC root only through a REACHABLE closure. The surfaces that make
a closure reachable are the frame slots that hold callable slots, each
frame's own closure identity (`Frame::retainedCallable`, set by the call
paths and by coroutine/generator construction), root-frame capture cells
(`FrameCaptureCells`), and the native-held closure registry (`LangFuncRef`
handouts register their callable; `LangFreeFunctionRef` drops the entry).
The blanket per-upvalue rooting that predated this rule is gone; the rc
audit ledger still counts every closed upvalue's unit because that unit
exists in real refcounts until the reaper releases it.

Consequences to keep in mind when touching call paths: every frame that can
run a code with an own-name read (`LoadSelf`) must carry
`retainedCallable`, and every holder of a borrowed upvalue array (frames,
generators, native refs) must anchor the owning closure for the array's
whole lifetime. A missing anchor is a use-after-free on resume, not a leak.

## rc — the production default

- Pure reference counting is the only reclamation path. Rounds fall back to
  drain-only work (newborn prune plus allocator drains, plus the dead-upvalue
  reap). There are no candidates, no sweeping, and no cycle reclamation.
- Upvalue allocations count toward the round trigger like every other heap
  allocation, so closure-only churn drives rounds (a dead upvalue's captured
  value is released by the drain round's reap pass).
- Invariant: rc equals the sum of the enumerable strong edges. This is the
  `corrupt == 0` hard invariant checked by `gc.rcAudit()`.
- Refcount-positive islands (cycles that refcounting cannot break) are kept
  until exit, by design. The exit canary classifies them, and
  `gc.collect("cycle")` (with root-marked seeds) reclaims them on demand.
- An explicit collect is deterministic: the record of freed objects can be
  asserted (`lastCollect.freed`), and island reclamation finishes within the
  call.

## cycle — the collector that production may enable

- Reference counting stays the main path. Trial deletion reclaims
  refcount-positive islands over the slice held in the candidate buffer
  (candidacy through purple decrements, one collector pin per candidate).
- Invariants: the scan never frees an rc>0 object without a validated island
  verdict. The cross-check expects the snapshot rc plus one pin, and on a
  mismatch the whole island is dropped from the round to stay safe.
  Truncation can only leak, never free live state.
- In an explicit root-marked round, candidate-pinned members are treated as
  live, because the pin looks like a reference from outside. Island
  reclamation happens in the automatic candidate rounds, and the pacing gate
  (100 ms) controls the drain rate.
- Prohibitions: candidates are created only by purple decrements
  (`GcUnrefNoCandidate` exists for collector bookkeeping), and no island
  member may be destroyed outside the reclamation tail.

## full — the forensic oracle

- Global mark-sweep with a grace ladder (0→1→2 rounds before a verdict)
  and the holder-island verdict. The mem_suite's leak verdicts key on this
  mode.
- The island verdict builds a reverse-edge map over the whole heap, including
  self-edges (an instance whose attribute holds itself closes its own
  component) and closure-through edges (an unmarked member's callable slot
  makes the closure's captured values island-internal). A holder-less verdict
  therefore means C++ memory outside the traced roots really holds the
  object; that is the KeepAlive direction and it is cached.
- The full round reaps dead upvalues BEFORE the mark (a dead upvalue's target
  is not a root under the closure rule and could be swept before a post-sweep
  reap released its unit), and once more between the slot-clearing cascade
  and the free loop, where the sweep pin absorbs the released units.
- Invariants: reachable state survives every round body, and unreachable
  reclaimables converge within the explicit cap. A permanent Ambiguous
  verdict names a leak: an object is still held alive by a GC root. It
  matches the issue #281 family signature, so report it as an issue and do
  not tune around it.
- Sweep-phase frees ignore refcounts for unmarked objects past grace. This
  is the only place in the runtime where rc>0 objects may be destroyed.

## collect boundaries (every mode)

- `gc.collect("cycle"|"full")` is synchronous at the statement level and
  convergent: it finishes within 8 rounds, and after that the state reads
  `truncated`. A request issued inside a GcGuard window defers to the next
  guard-free cadence window; a script that ends before arrival leaves the
  state `deferred`, and the teardown drain is the final guarantee.
- Requests merge with the automatic machinery already in flight. While a
  merge resolves, the second collect's state may legitimately read
  `deferred`/`none`.
- Results are visible only through `gc.stats()["lastCollect"]`.

## ALANG_NO_COLLECTORS discipline

This compile switch strips the collectors from the link (gc_cycle and
gc_full are removed; the forensics helpers stay). It is a compile-time gate,
not a CI burden:

- `gc.collect` refuses to register; a binary built with the flag that
  requests cycle or full aborts immediately at startup.
- Build it after every change that touches gc (`bash build.sh -N`); restore
  the normal build with a full `bash build.sh`, because incremental builds
  do not flip the CMakeCache switch.
- rc behavior must be identical with the collectors stripped. If a change
  needs a collector symbol outside the `if constexpr (kGcCollectorsBuilt)`
  guards, the layering is wrong.
