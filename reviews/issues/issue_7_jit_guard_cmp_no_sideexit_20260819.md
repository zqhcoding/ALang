# Issue 7: JIT `GUARD_CMP` 未在分支条件翻转时 side-exit，循环内 `if` body 被永久跳过

- **问题编号**: 7
- **问题分类**: JIT 正确性 bug（trace guard / side-exit 失效）
- **风险等级**: **致命**。任何「循环内含 `if` 分支且条件在 trace 录制后翻转」的程序，body 会被静默永久跳过，结果错误且无报错。这覆盖了相当大一类真实程序（带状态翻转或相位切换的热循环）。
- **日期**: 2026-08-19
- **状态**: **resolved**（2026-08-21 审计方三平台验收通过）
- **来源**: 编写 Stage 2 JIT 专项测试 P0 测试 `test_guard_type_fail` 时发现：循环内 `if i == M { v = <new> }` 在 M >= kHotThreshold(1000) 后赋值丢失

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §22 JIT：trace 录制后，guard 须在运行时条件与录制期不一致时 side-exit 回解释器，由解释器执行未录制路径。循环内 `if` 分支条件翻转时，body 必须被执行。
- 解释器模式（`--jit=disable`）下所有 case 均正确，证明语义本身清晰，bug 在 JIT。

## 实际实现源码证据（JIT dump）

`/tmp/jitdbg.al`（`v=0; while i<3000 { if i==1001 {v=0.5}; acc+=v; i++ }`）的 `--jit-dump` 输出：

```
Trace IR (arm64, codeIndex=0 loopStartPc=6):
  [0] GUARD_TYPE  local=33 ... pc=7          # guard i is int
  [1] LOAD_LOCAL  local=33 res=int           # load i
  [2] LOAD_CONST_INT 3000
  [3] GUARD_CMP   a=i(1) b=i(2) exitId=1 pc=7 # i < 3000
  [4] LOAD_CONST_INT 1001
  [5] GUARD_CMP   a=i(1) b=i(4) guardId=21 exitId=2 pc=8   # i == 1001  ← 关键
  [6] GUARD_TYPE  local=32 ... pc=11          # guard acc is int
  [7] LOAD_LOCAL  local=32 res=int            # load acc
  [8] GUARD_TYPE  local=31 ... pc=11          # guard v is int
  [9] LOAD_LOCAL  local=31 res=int            # load v
  [10] ADD_INT    a=i(7) b=i(9)               # acc + v (int path)
  [11] STORE_LOCAL local=32                   # store acc
  [12] LOAD_CONST_INT 1
  [13] ADD_INT    a=i(1) b=i(12)              # i + 1
  [14] STORE_LOCAL local=33                   # store i
  [15] JUMP                                    # backedge
```

录制发生在 i=1000（hot counter 达 kHotThreshold=1000）。此时 `i == 1001` 为 **FALSE**，trace 走 not-taken 路径（跳过 `if` body）。`[5] GUARD_CMP i==1001 exitId=2 pc=8` 应在后续迭代 i==1001 时（比较结果翻转为 TRUE）side-exit 到 pc=8（if body 入口），由解释器执行 `v = 0.5`。

实际行为：i 到 1001 时 guard 没有 side-exit，trace 永久跳过 body，`v = 0.5` 从不执行，v 保持 int 0，acc 全程累加 0。输出 `v=0 acc=0`（正确值应为 `v=0.5 acc=999.5`）。

## 根因定位

`GUARD_CMP` IR 节点的代码生成 / 运行时 side-exit 路径有缺陷：当比较结果与录制期不一致时，未跳转到 `exitId` 指向的 side-exit stub。可能的具体位置：

- `lang/c/jit/trace_compiler_arm64.cc`（ARM64 `GUARD_CMP` 发射逻辑，对应 IR op=32）：条件比较后分支到 side-exit 的逻辑可能反转或漏发；
- `lang/c/jit/trace_compiler.cc`（x86-64 同逻辑）；
- `lang/c/vm/vm.cc` `HandleJitSideExit`（side-exit 入口）：pc 回填是否指向 if body 入口而非下一条指令。

审计方未深入编译器内部定位到具体行（属开发者修复职责），但 IR dump 明确指向 `[5] GUARD_CMP` 节点失效。

## 复现实验（2026-08-19，release binary，macOS arm64）

**最小复现 A**（int 赋值，排除类型变更因素）：

```al
v = 0
acc = 0
i = 0
while i < 3000 {
    if i == 1001 { v = 5 }
    acc = acc + v
    i = i + 1
}
<: v    # JIT: 0（错）；--jit=disable: 5（对）
```

| 模式 | v | acc | 结果 |
|------|---|-----|------|
| default JIT | 0 | 0 | ✗ body 永久跳过 |
| `--jit=disable` | 5 | 9995 | ✓ |

**最小复现 B**（float 赋值，原发现 case）：

```al
v = 0; acc = 0; i = 0
while i < 3000 { if i == 1001 { v = 0.5 }; acc = acc + v; i = i + 1 }
<: v   # JIT: 0；--jit=disable: 0.5
```

| M（翻转点） | default JIT 行为 | 说明 |
|-------------|------------------|------|
| 999 | 正确（v=0.5, acc=1000.5） | 翻转发生在 hot threshold 之前，录制时分支已处于翻转后的相位，trace 含 body |
| 1000 | 无限循环（timeout 124） | 录制恰在翻转迭代启动，trace 录制/编译路径损坏 |
| 1001 | v=0, acc=0（body 跳过） | GUARD_CMP 未 side-exit 的典型表现 |
| 1500/2000/2500 | v=0, acc=0 | 同 1001 |

M=1000 的无限循环是同一 bug 在「录制期翻转」路径下的另一种表现，根因可能在录制器对分支翻转迭代的处理（`lang/c/jit/trace_recorder.cc` 录制 `if` taken 路径与 backedge 时状态混乱）。

## 危害与现象

- 循环内 `if` 分支条件在 trace 录制后翻转时，body 被静默跳过，无报错，结果完全错误。
- 若翻转点恰为录制迭代（M=1000），程序进入无限循环（更严重，CPU 100% 占用）。
- 审计方 Stage 2 的 P0 测试 `test_guard_type_fail` / `test_guard_cmp_evict` 直接暴露此 bug（预期失败，作为回归守卫保留）。
- 此 bug 与 Issue #6（`-j=disable` 失效）叠加，曾导致审计方误判为「解释器 bug」并耗费大量排查时间。修复 Issue #6 之后才定位到 JIT。

## 修复方案（审计方定位，待开发者实现）

1. 审查 `GUARD_CMP`（IR op=32）在 `trace_compiler_arm64.cc` / `trace_compiler.cc` 的发射逻辑：确认比较后条件分支的方向（taken=side-exit vs fall-through=continue trace）是否正确，以及 side-exit 目标 `exitId` 是否对应正确的 `pc`（if body 入口 vs 比较下一条）。
2. 验证 `HandleJitSideExit`（`vm.cc:8130`）回填的 `pc` 是否让解释器从 if 比较处重新执行（从而正确进或不进 body），而非跳过比较。
3. 单独排查 M=1000（录制期翻转）的无限循环路径，可能需要在 `trace_recorder.cc` 录制 `if` taken 路径时 abort 或正确处理相位切换。
4. 修复后用本 issue 的最小复现 A/B 及 Stage 2 的 `test_guard_type_fail` / `test_guard_cmp_evict` 回归。

## 复现测试用例

最小复现 A（上述 `/tmp/jitdbg2.al`）即可作为守卫。Stage 2 测试 `tests/jit/test_guard_type_fail.al` 与 `tests/jit/test_guard_cmp_evict.al` 即基于此 bug 设计，当前预期失败，修复后应通过。

## 备注

- 审计方已按纪律不改 ALang 实现；定位到 IR 节点级别，具体修复行待开发者。
- 此 bug 严重程度高于 Issue #6；建议优先修复。
- 修复 Issue #6（`-j=disable`）是验证与回归本 bug 的前提，否则禁用 JIT 的对照基线本身失效。

## 开发者修复记录（2026-08-20）

根因在 trace recorder：`Compare*JumpFalse` 只记录比较 opcode 与 jump target，没有记录录制时实际走的是
fall-through 还是 jump 路径。条件在后续迭代翻转时，guard 因此无法选择正确的反向条件与 side-exit 语义。

修复内容：

- 录制比较前读取 VM 中的实际 lhs/rhs，计算录制期比较结果；
- 录制期为 true 时保留原比较，翻转时退出到 jump target；
- 录制期为 false 时反转 int/float 比较 opcode，翻转时退出并由解释器重新进入未录制路径；
- 覆盖普通栈比较、local/const 融合比较及 local/local 融合比较；
- 删除 4 个 Issue #7 守卫的预期失败 `.expected` 文件，使其转为正常成功测试。

验证结果：Linux release 与 Windows ASan 下 JIT 测试全部通过；
`test_guard_cmp_flip_int`、`test_guard_int_to_str`、`test_guard_type_fail`、`test_jit_nested_guard` 均 exit 0。
状态更新为 resolved；审计方三平台验收通过（2026-08-21）。
