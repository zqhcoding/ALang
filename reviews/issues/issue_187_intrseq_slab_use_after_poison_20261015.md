# 187 — [vm/heap] nondeterministic use-after-poison in IntrSeq on fresh compiles: identical source flips between PASS and ASan abort across processes

## Category
VM / memory safety / compiler-produced layouts

## Risk
High. This is the worst case for triage: the same source, compiled fresh in a new process
each run, alternates between a fully green run and an ASan use-after-poison abort, with no
cache and no input difference. Any suite running the ASan build flakes per process. Release
builds read the poisoned slot silently; the worst case is wrong values.

## Date
2026-10-15

## Status
tofix (2026-10-16 red-side disposition: the two writer-side sources of the f7
poison read are fixed. (a) the GC temp-root invisibility (#186, `7ae0fd26` shared
temp-root registry). (b) concurrent container mutation racing against unguarded
intrinsic/iterator reads (`ad1d86bc`: the early .len fast path, list slicing,
and container-backed iterator advances now take the container lock;
IntrSeq/iter/next all route through it). Full-TSan instrumentation reports
zero races on the FA boot and the churn guards (`docs/agents/tsan.md`).
Blue-side re-verification follows the downstream ut_model_tree multi-process
flip protocol)

## Observed behavior (measured)
Downstream consumer project FreeAccess (macOS arm64 ASan build), unit suite `ut_model_tree.al`
(pure-logic suite; imports only the consumer's model/config/fsops modules):

- With the model class at shape A the suite passes 96/96 (repeatedly, fresh compile each run).
- Adding ONE uncalled 10-line method to the same class (shape B) or simply re-running shape A
  again later flips the suite to a deterministic-per-period ASan abort; across processes the
  outcome for byte-identical sources differs:

```
==72115==ERROR: AddressSanitizer: use-after-poison on address 0x00010c5ed238
READ of size 8
    #0 std::__1::vector<lang::vm::Slot, lang::vm::SlabAlloc<lang::vm::Slot>>::size() const
    #1 lang::vm::VM::IntrSeq(unsigned long, unsigned long, unsigned long, lang::vm::Slot const&)
    #2 lang::vm::VM::InstCallIntrin(long)
    #3 lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)
    #4 lang::vm::VM::RunCoroUntilDone(...)
```

- The poisoned address carries `f7` shadow (ASan container-annotation poison from a
  `vector<Slot>` using the runtime's `SlabAlloc`), read through `size()` inside the sequence
  intrinsic path. An intrinsic received a `vector<Slot>` whose container storage was already
  destroyed or never finished construction.
- Toggle experiment (same suite, same everything, only the class shape differs):
  shape A (without the method) passes 96/96; shape B (with the method) aborts; later, the
  same shape-A bytes abort again on a different process. The class holds ~40 methods and
  ~30 fields plus a set of tree-navigation dicts/lists. The corruption surfaces in whichever
  test touches the affected intrinsic first.

## Impact
Per-process nondeterministic memory corruption behind plain class definitions makes the ASan
build unusable as a suite gate (flaky reds with no source change) and risks silent data
corruption in release builds. It is related to, but distinct from, the module-cache UAF
(use-after-free) filed alongside it: that one is deterministic per workload and involves
`BytecodeCache::Load`, while this one fires on fresh compiles with no cache involvement and
points at `SlabAlloc`/`vector<Slot>` container lifetime in the intrinsic call path.

## Root-cause direction
`VM::IntrSeq` (`lang/c/vm/vm.cc`) reads `vector<Slot>` payload through
`SlabAlloc<lang::vm::Slot>`; the container annotations (`f7` poison) indicate the vector was
destroyed (or its storage re-poisoned) while a slot referencing it stayed live on the VM stack.
This is a lifetime/ownership gap between intrinsic argument marshalling and the caller frame,
likely sensitive to allocation order (which is why the class shape shifts the odds and ASLR
shifts the outcome). Audit `InstCallIntrin` argument staging versus `RunCoroSlice` frame slots,
and the `SlabAlloc` container-annotation pairing (poison on dealloc / unpoison on alloc).

## Reproduction
Downstream consumer repo, ASan build (paths neutralized; `AL_BIN` = this runtime's
`output/bin/al`, `AL_MODULE_PATH` = the ATUI native lib dir):

```
cd <consumer-checkout>/tests/ut
rm -rf .alc <consumer-checkout>/.alc
AL_MODULE_PATH=<atui-native-lib> $AL_BIN ut_model_tree.al   # pass or abort, per process
AL_MODULE_PATH=<atui-native-lib> $AL_BIN ut_model_tree.al   # repeat: outcome can flip
```

The class-shape toggle that stabilizes/destabilizes the run is the addition of one uncalled
method to the consumer's `Model` class (a 10-line read-only helper); both shapes are
byte-available in the consumer's working tree history. There is no stdlib-only minimal repro
yet. The trigger is the compiled shape of a ~40-method/30-field class, not a specific statement.
