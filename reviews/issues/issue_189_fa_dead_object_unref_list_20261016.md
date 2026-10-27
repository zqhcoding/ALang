# 189 — [vm/gc] dead-object unref on a freed "list" Object in a downstream FA session: sweep-live free vs refcount double-unref undetermined; forensic probes added

## Category
VM / GC / memory safety

## Risk
高 — detector-guarded abort ([SLABDEAD]) ~31 minutes into a real terminal-app session; the victim
is a 208-byte list Object unref'd after its slab memory was already released. Without the detector
the same sequence is a silent use-after-free (wild refcount decrement on freed memory). Synthetic
soaks do not reproduce it, so release users hit it stochastically under sustained interaction.

## Date
2026-10-16

## Status
CLOSED BY SIBLING CASE (2026-10-27)

The forensic capture (sweep-live free ring + FRAMEREC + per-instruction refcount balance) fed
the unified-release investigation filed as the same-numbered sibling ticket
(`issue_189_park_swap_redispatch_race_20261016.md` cross-references this capture; the bust
classification chain landed in the FA dead-object unref family tracked under the
`issue_191_fa_dead_object_unref_capture2_20261027` ledger row). The unified child-release
rework (ReleaseChildSlot on every rc destruction path + container-iterator pinning + scheduler
queue gate, commits `6b6d2638`/`f2987f88`/`d6464da2`) closed the premature-free face this
capture exhibits: blue acceptance 2026-10-27 passed the dual-platform mem_suite gate
(29/29, key_member FAIL→PASS) and the forensic probes stayed silent across the soak corpus.
No tree-side repro exists for this capture (downstream session only); any future
`[SLABDEAD]` bust re-opens with the classification protocol below.

## Observed behavior (measured)
Downstream consumer project FreeAccess (terminal file manager on this runtime), interactive pty
session, ~31.7 min in (steady 1899634 ms), release binary with the memory forensics layer enabled:

```
[SLABDEAD] unref on freed object: obj=0x72184b973e10 loadedCount=0x000000004d2cf111
[CRASH] vm frame: coro=3 hf=0x72184edbc610 state=1 fn=AnsiLexer::Feed
        (code type=1 idx=962 pc=50) stack=3/32 src=.../atui/event/ansi_lexer.al
```

Decisive details from the dump:

- Victim: bucket-4 (reqSize 208) Object whose className SSO payload at +0x30 reads `"list"`;
  the freed-state canary qword `0x5afec0debaadf00d` at +8 is intact.
- The per-thread slab-op ring ends with `free-push bucket=4 node=0x72184b973e10 reqSize=208` as
  the **last** operation — the faulting thread freed the victim and issued the busting
  `GcUnref` with **zero intervening slab operations** (no allocation, no other free between).
- `loadedCount=0x4d2cf111` is pointer garbage, confirming post-free reuse of the header word.
- The frame record is refreshed at slice claim (stale-by-design): the recorded `pc=50` is the
  claim point of `AnsiLexer::Feed`; the slice continues through `StoreAttrImm`
  (`this._pendingSince = time.monotonicMs()`, stores an int — no list involvement) and
  `LoadLocalReturn evs`, after which the caller (stdin pump loop) resumes. The busting unref is
  therefore not attributable to a list-valued operand at that pc; the free + unref pair is
  back-to-back refcount/teardown traffic around the Feed return path.
- coro 3 is the stdin pump; the lexer's event list (`evs`) is created, filled, and returned per
  chunk — the churn the victim's size signature matches.

## Ruled out (static audit, this investigation)
- `Slot` assignment operators (destroy-then-copy order safe for all slot combos, `slot.h`).
- For-in protocol: `iterSlot` copy is balanced by `PopBack`; the hidden iterator frame local keeps
  the iterated list traced (`core/ops/attr.cc` InstForInAdvance).
- List method temporaries are temp-rooted (`core/builtin/list_methods.cc`).
- `flatAttrs` mark/clear symmetry: `MarkProcessOne` (gc.cc:528) and `ClearChildSlots`
  (gc.cc:994) both cover `attrs` + `flatAttrs` + `listData/dictData/setData` + payloads.
- `GcMarkRoots` (`core/gc_roots.cc`) traces every holding structure: all executor frame stacks
  (incl. swapped-out running stacks and saved coro stacks), scheduler queues,
  `inFlightDrives_`, module + native-module caches, open/closed upvalues, stdin/stdout-blocked
  and natively-parked coroutines, sync payloads, exit handlers, and the C++ call-result
  retainer set.
- ATUI native modules hold no persistent GC slots (raw `CellBuffer*` in `__ctx` only);
  the pty module has no threads and never touches slots outside the safepoint quorum.
- `AnsiLexer::Feed` bytecode: per-instruction refcount balance verified against the `-c` dump.
- The `CallFunctionAndReturn` untraced-result window (`core/eval.cc:418`) is pool-thread-only;
  not reachable in this session shape (pure bytecode driver, coroutine on an executor).

## Remaining candidate classes
1. **Sweep-live free (mark-roots gap)** — SweepPhase frees unmarked Objects regardless of
   refcount (gc.cc SweepPhase; only String/Bytes get the refcount>0 keep-alive). A list held
   somewhere the marker cannot see (or a cycle member whose holder is invisible) is freed under
   a positive refcount; the holder's next slot op unrefs freed memory.
2. **Refcount double-unref (arithmetic bug)** — a missing `GcRef` on some copy path lets the
   count hit zero early; the second owner's unref then touches freed memory.

The original log predates the free-path/sweep-live rings, so the two cannot be told apart
retroactively. Both are now instrumented (see below).

## Instrumentation added (commit `5e594096`)
- **Sweep-live ring**: SweepPhase records every unmarked non-string object freed with
  `refcount > 0` (node, count, className) into a fixed 16-entry ring; every dead-object bust
  replays it as `[CRASH] recent sweep-live frees`.
- **Free-path tag**: the recent-frees ring tags each free `path=sweep` (GC sweep) vs `path=rc`
  (refcount destroy).
- Both replay into every `[SLABDEAD]`/`[SLABCANARY]`/bust dump; gated behind `AL_MEM_DEBUG=1`
  (zero cost otherwise). Validated: a self-referencing list cycle fires
  `[SWEEPLIVE] ... cls=list count=1`; cycle-free churn stays silent.

## Soak results (synthetic harness does NOT reproduce)
- Idle-input soak (arrows/mouse/Enter batches, 20 s gaps): 98 batches / 35 min — PASS.
- GC-stress soak (`AL_GC_THRESHOLD=20000` + `AL_MEM_DEBUG=1` + `AL_FRAME_REC=1`):
  157 batches / 30 min — PASS.
The real-session crash needed ~32 min of genuine interactive use; the metronomic synthetic
driver never triggered it.

## Impact
Stochastic dead-object abort (or silent UAF without the detector) in long interactive sessions of
downstream pty apps; no reproduction outside real interaction cadence so far.

## Reproduction / monitoring
Run the downstream app with the probes enabled and wait for the next bust; the dump then
classifies the root cause on its own:

```
AL_MEM_DEBUG=1 AL_FRAME_REC=1 AL_MODULE_PATH=<atui-native-lib> $AL_BIN main.al
# on [SLABDEAD]:
#   victim listed in "[CRASH] recent sweep-live frees"  -> class 1 (mark-roots gap)
#   victim only in "[CRASH] recent frees ... path=rc"   -> class 2 (refcount arithmetic)
#   FRAMEREC ring names the exact instruction site
```

Synthetic drivers (no repro, kept for regression watching): soak under
`/tmp/fa_idle_soak.al` conventions — pty-spawned FA session, sporadic key batches, bust scan on
capture (`[SLABDEAD]`/`[SLABCANARY]`/`AddressSanitizer`).

## Root-cause direction
Once classified: for class 1, audit the holder class named by the sweep-live ring (className +
count) against every C++-local/persistent holding path in that session; for class 2, diff the
victim's expected owner set (from FRAMEREC context) against the refcount arithmetic at the
`path=rc` free site.
