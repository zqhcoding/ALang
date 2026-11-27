# 190: [vm/gc] boot-time abort: any module import crashes VM construction with ASAN use-after-poison in GcStringPool::Intern

## Category
VM / GC / slab allocator (boot path)

## Risk
高 — every program containing at least one module import aborts at startup on the ASAN build
(exit 134, use-after-poison inside `GcNew<GcString>`). The failure was intermittent earlier in
the day (import-bearing scripts booted cleanly multiple times) and became deterministic within
hours, so release users hit it stochastically depending on heap layout. All downstream test
suites that import modules are currently unable to run.

## Date
2026-10-16

## Status
resolved（2026-11-11 审计方本机 ASan 全矩阵验收通过：AL_MEM_DEBUG=0 import boot 8/8 exit 0、AL_MEM_DEBUG=1 2/2、test_string_const_cache_uaf.al --double PASS、ASan 构建 module 类目 36/36 ×3 轮全绿；2026-10-16 开发方修复落树：根因双面——①门控不对称（主导，解释
AL_MEM_DEBUG=0 的确定性）：`SealSharedSlot`（carve 封毒 + 金丝雀）无条件生效于
ASan 构建，而 pop 路径的 unpoison 与 Free 路径的封毒被 `MemDebugOn` 门控，
所以 =0 时 carve 页槽位被封毒且交付前无人解除，每个新 carve 页的分配必然
use-after-poison（import 程序的 Intern 风暴触发 carve → 必崩）；②mmap 陈旧
shadow 继承 + carve 首槽直返无 unpoison（=1 交互会话的 1-in-N 面）。
SPEC 引用：`A_LANG_SPECIFICATION.md` §21.7（slab 槽位生命周期 live→freed→
handed out 的毒 shadow 建立与解除必须成对且同门控）、§22.3。验收档案
`tofix_issue_190_resolved.md`。

## 复现测试用例

- **守卫（已入库，绿）**：`tests/module/` 全类目（每个测试都 import 模块并在
  VM 构造期走 Intern → carve 路径；ASan 构建三模式即守卫）+ 精确复现
  （`tests/cache/test_string_const_cache_uaf.al` --double 压 VM 构造 Intern）；
- **单据原生复现**（本单复现命令节，`AL_MEM_DEBUG=0` + `import fs`，修复前
  134 确定性、修复后 8/8 exit 0 已验证）。

## 修复记录（开发方）

1. `aa1687f0`：AllocPage mmap 后整页解除陈旧 shadow（`::mmap` 绕过 ASan
   拦截器 → 新映射继承先前映射的 f7/fd 残毒，VA 复用运气相关 = 交互会话
   1-in-N 面）；Refill carve 分支首槽交付前显式 unpoison（此前唯一无
   handout-unpoison 的交付路径）。
2. 本单（门控对称）：`SealSharedSlot` 与金丝雀读者（CheckCanaryOne/Chain）
   补 `MemDebugOn` 门控——与 Free 封毒、pop 解除同门控；`AL_MEM_DEBUG=0`
   下整层（金丝雀+毒）彻底关闭，=1 下完整开启。
3. 验证：单内复现表全绿（AL_MEM_DEBUG=0 import 8/8 exit 0、control 4/4）；
   FA 交互启动 ×6（AL_MEM_DEBUG=1）0 崩；放大器浸泡（stress+GC1+终端事件）
   ASan 干净；聚焦套件三模式全绿。

## Observed behavior (measured)
`al <script>` aborts during `VM::VM` construction whenever the entry script contains at least
one import statement. Two ASAN access shapes were captured at the same site:

```
==54079==ERROR: AddressSanitizer: use-after-poison on address 0x000107eeffa7
READ of size 1 at 0x000107eeffa7 thread T0
    #0 std::__1::basic_string<char, char_traits<char>, lang::vm::SlabAlloc<char>>::__set_short_size(...)
    #1 ...::__init_internal_buffer(unsigned long)
    #2 ...::__init(char const*, unsigned long)
    #5 lang::vm::GcString::GcString(std::__1::basic_string<char, std::__1::char_traits<char>, std::__1::allocator<char>> const&)
    #7 lang::vm::GcNew<lang::vm::GcString, std::basic_string<char, ...> const&>(...)
    #8 lang::vm::GcStringPool::Intern(std::__1::basic_string<char, ...> const&)
    #9 lang::vm::VM::StabilizeConstants(std::__1::vector<lang::compiler::Constant, ...>&)
    #10 lang::vm::VM::VM(std::__1::vector<lang::compiler::Code, ...> const&, std::__1::basic_string<char, ...> const&, bool)
    #12 main
Shadow bytes around the buggy address:
=>0x000107eeff80: f7 f7[f7]f7 ... 00 00 ...
  Poisoned by user: f7
```

An earlier capture of the same flow aborted with `WRITE of size 24` through
`__init_internal_buffer` instead of the `READ of size 1` through `__set_short_size` — same
frames, different member access, both touching slab-poisoned memory while constructing the
`GcString` for a constant.

Decisive counters from the abort dump:

- `gc rounds: (none collected yet)` — no GC round has run; the crash is pure boot path.
- `recent frees: (none recorded)` / `slab busts: none recorded` — the slab forensics rings are
  empty; the poisoned region was never released through the instrumented free path.
- `thread cache lens: [1022,680,0,0,...]` — bucket 0 (64 B) and bucket 1 (96 B) thread caches
  are heavily populated at crash time; constant interning is intense short-string traffic.
- Shadow pattern `f7 f7 f7 ... 00 00` — the accessed slot sits inside a run of user-poisoned
  (slab-quarantined) bytes adjacent to live slots.

Trigger isolation (all with `AL_MEM_DEBUG=0`, same binary, same machine, one session):

| Shape | Result |
|---|---|
| Entry with no imports (`x = 1`) | 8/8 exit 0 |
| Entry importing stdlib only (`import fs`, `import os`) | 6/6, 8/8 exit 134 |
| Entry importing one pure-ALang atui module (`events`) | 8/8 exit 134 |
| Entry with the event-layer import set (events + tempo + ansi_lexer + keymap + dispatcher) | exit 134 |
| Entry importing a local 50-constant synthetic module | 134 |
| Entry importing modules plus running real workload code | 134 |
| Same scripts with bytecode cache disabled (`-b=disable`) | 134 (cache ruled out) |
| Module source copied to a fresh path and imported from there | 134 (stale-cache ruled out) |
| Relative / dot-slash / absolute entry path spellings | 134 (path shape ruled out) |

Earlier the same day, the same binary booted import-bearing scripts successfully (a CodeEditor
source-splitting benchmark ran clean several times), so the abort is heap-layout dependent and
drifted from intermittent to deterministic as the session progressed.

## Impact
- Any module-importing program fails to start on the ASAN build; the failure mode on a
  non-ASAN build is unknown (poisoning is ASAN-only, so the underlying slot misuse may be
  silent corruption).
- Downstream widget/app test suites (which all import modules) cannot execute.

## Root-cause direction
`VM::StabilizeConstants` interns the merged constant pool of the entry script plus every
imported module into `GcStringPool` at VM construction. The `SlabAlloc`-backed
`std::string` inside `GcNew<GcString>` writes into a slot the slab allocator itself has
poisoned (shadow `f7`) — i.e. the allocator handed out a poisoned region without unpoisoning
it (or unpoisoned the wrong range). Candidates, ordered by likelihood:

1. Allocation fast path reusing a thread-cache slot (buckets 0/1 are hot at crash time)
   without the ASAN unpoison call, or unpoisoning a stale size-class range — plausibly a
   regression in the freshly rebuilt binary; earlier builds from the same day booted the same
   scripts.
2. Bump-path page carve-up poisoning boundaries that a subsequent slot allocation straddles.
3. `StabilizeConstants` interning volume interacting with a slab bucket boundary (no-import
   entries intern a tiny pool and never crash; any import pulls in module machinery strings
   and crashes).

## Reproduction commands
Neutralized; `AL_BIN` points at the deployed ASAN build.

```bash
export AL_MEM_DEBUG=0
printf 'import fs\n' > /tmp/al_repro_190.al
"$AL_BIN" /tmp/al_repro_190.al ; echo "exit=$?"     # expected 0, observed 134
printf 'x = 1\n' > /tmp/al_repro_190_control.al
"$AL_BIN" /tmp/al_repro_190_control.al ; echo "exit=$?"   # 0/8 -- the control stays clean
```

The abort is not tied to the entry file name or location. A downstream test suite (spawn
fixtures over the import shapes above, repeated because of the heap-layout dependence)
currently pins this contract and fails on every run.
