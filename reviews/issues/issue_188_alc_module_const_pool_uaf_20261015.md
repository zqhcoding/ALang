# 188 — [vm/cache] module .alc cache-hit frees the module constant pool: heap-use-after-free in ConvertConstType during class construction

> Renumbered from a second #186 (same-day collision with
> `issue_186_gc_temp_root_thread_local_sweep_20261015.md`); keeps the next
> free id per the increment protocol.

## Category
VM / bytecode cache / memory safety

## SPEC reference
`A_LANG_SPECIFICATION.md` §20 模块字节码缓存（`.alc` 往返必须与源编译语义一致：
常量池反序列化后的生命周期与 VM 可见性等同于源码编译产物）；§21.6 GC 引用计数
规则（所有权移交/调用末扫除——反序列化产物归属 VM 后不得依赖短寿命源池）。

## Risk
高 — deterministic ASan heap-use-after-free (SIGABRT) on every cache-hit run of the affected
dependency set; the same workload passes on a fresh compile. Silent (non-ASan) builds likely read
freed-but-intact memory, so release users may see corrupted string constants instead of a crash.
The downstream test runner masks it today only because it clears `.alc` before every suite.

## Date
2026-10-15

## Status
tofix (2026-10-16 red-side disposition: root cause pinned —
`VM::StabilizeConstants` re-pointed only str/fstr payloads, leaving bytes
constants referencing the load call's dying chunks; the class-attr compiler
path also dropped strLen for bytes literals. Fix `2e98a3a6` re-points bytes
into the interned pool and records lengths on every cross-code copy. The
extended cache guard reproduced the UAF pre-fix (downstream ASan,
`InstLoadConst`, rc=134) and passes fresh+cached post-fix; full suite green.
Details in `tofix_issue_188.md`)

## Observed behavior (measured)
Downstream consumer project FreeAccess (terminal file manager built on this runtime, macOS arm64
ASan build of `output/bin/al`), its unit suite `ut_preview_entry.al`:

- COLD cache (fresh compile of the module set): PASS.
- The same run with the WARM cache (all modules loaded from `.alc`): ASan abort, 4/4 runs,
  rc=134, in every run identical shape:

```
ERROR: AddressSanitizer: heap-use-after-free ... READ of size 3 (strlen)
    #1 lang::vm::VM::ConvertConstType(lang::compiler::Constant const&)+0x1aa8
    #2 lang::vm::VM::InstNewObject(long)+0x2eec
    #3 lang::vm::VM::RunCoroSlice ...  fn=Surface::SetCell (code type=1 idx=67 pc=78)
freed by:
    lang::vm::StableVector<std::string, 5ul>::FreeChunk / ~StableVector
    lang::compiler::Code::~Code  ->  std::vector<lang::compiler::Code>::clear
    lang::vm::VM::LoadAlcBytecode(...)+0x26c
allocated by:
    lang::vm::StableVector<std::string, 5ul>::AllocChunk / emplace_back
    lang::compiler::Compiler::StabilizeModuleCodes(std::vector<lang::compiler::Code>&)+0x4f8
    lang::compiler::BytecodeCache::Load(...)+0x1628
    lang::vm::VM::LoadAlcBytecode(...)+0x1bc
    lang::vm::VM::InstImportModule(long)+0x2018
```

Reading: `BytecodeCache::Load` deserializes the module codes and `StabilizeModuleCodes` copies the
constant strings into per-`Code` `StableVector<string>` chunks. `LoadAlcBytecode` then keeps a
LOCAL `std::vector<Code>`; when that local dies at the end of the load (+0x26c, after
registration), the stabilized chunks are destroyed — but something registered with the VM
(constant pool / class table) still holds `Constant` records whose string payloads point into the
freed chunks. The first later `InstNewObject` that converts one of those constants (here: a class
construction inside `Surface::SetCell` of the cached `surface.al` module, long after the import
finished) reads the freed payload. The freed region is a 768-byte `StableVector` chunk; the
`[CRASH]` dump shows the UAF firing during the app's run loop (timer/event phase), i.e. long after
the import completed.

- Removing any SINGLE module's `.alc` from the warm cache does NOT avoid the crash (each variant
  still aborts): the dangling registration is not tied to one deserialized module, consistent with
  the local `vector<Code>` destroying whichever module loads last (imports are lazy, executed
  mid-run — the free stack has `InstImportModule` under `RunCoroSlice`).
- The minimal single-module reproduction attempt below does NOT reproduce: the trigger needs the
  larger multi-module dependency shape (14+ cached modules, classes instantiated long after their
  import, cross-module class table references).

## Impact
Any downstream running the ASan binary with warm module caches crashes deterministically once the
affected constant is converted. Non-ASan builds risk silently corrupted string constants (same
dangling read). Cache reuse is the standard fast path, so this blocks trusting `.alc` in
long-lived processes.

## Root-cause direction
`VM::LoadAlcBytecode` (`lang/c/vm/vm.cc`): the lifetime of the stabilized `StableVector` chunks
owned by the deserialized `Code` objects must outlive the VM-visible constant/class registrations
that point into them. Either (a) the local `vector<Code>` must be moved into VM-owned storage
instead of destroyed, (b) `ConvertConstType`'s payload references must be copied into VM-owned
memory at registration, or (c) `StabilizeModuleCodes` must target a pool that outlives the load
call. Note the interplay with `compiler::Code::~Code()` freeing `StableVector` chunks — whichever
side owns the strings must be the single owner for the VM-visible copies.

## Reproduction
Downstream consumer repo, ASan build, deterministic (paths neutralized: the suite lives under the
consumer's `tests/ut/` and imports the consumer's own module tree plus this runtime's ATUI
sibling checkout; `AL_BIN` = this runtime's `output/bin/al`, `AL_MODULE_PATH` = the ATUI native
lib dir):

```
cd <consumer-checkout>/tests/ut
rm -rf .alc <consumer-checkout>/.alc
AL_MODULE_PATH=<atui-native-lib> $AL_BIN ut_preview_entry.al   # fresh: PASS
AL_MODULE_PATH=<atui-native-lib> $AL_BIN ut_preview_entry.al   # cached: ASan UAF, rc=134
```

In-repo minimal fixture (does NOT reproduce today; kept as a regression guard for the fix —
it pins the "class construction constants survive a cache-hit import" invariant):
`tests/cache/string_const_mod.al` + `tests/cache/test_string_const_cache_uaf.al`
(`tests/run.sh --double` two-round convention: fresh PASS, cached PASS required).
