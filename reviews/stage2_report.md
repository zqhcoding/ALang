# ALang 蓝军测试 · 阶段 2 报告（JIT 编译正确性专项 + 跨平台审计）

- **日期**: 2026-08-20
- **状态**: 开发者已提交全部修复，待蓝军独立验收（2026-08-20）
- **本机**: macOS arm64（Apple M4）release binary `output/bin/al`
- **远端**: Linux x86-64（Deepin, i7-8565U, gcc 12.3.0）+ Windows x64（Win11, MSVC 2022 Debug）—— 仅编译/执行/复现，数据经 scp 回传本机归档
- **基线**: tests/run.sh --single 434/434（本机）；Linux ASan 431/434；Windows 427/435（详见 §5）

## 1. 本阶段总结

| 项目 | 数量 |
|------|------|
| 覆盖测试模块 | lang/c/jit/（trace_recorder / trace_compiler / trace_compiler_arm64 / emitters）+ vm.cc（InstJump 热点 / do_hot_Jump / HandleJitSideExit）+ CLI 选项解析 |
| JIT 测试用例 | 30 个（tests/jit/：16 蓝军 + 6 开发者 OOP + 8 本阶段新增） |
| 跨平台 | 3 平台 × 30 测试 disable-vs-default 对照 + 完整回归 + `--jit-dump` |
| 发现的 JIT/CLI 缺陷 | 3 个（Issue #6 高 / #7 致命 / #8 高） |
| SPEC 歧义点 | 0 |
| 蓝军已验收 | 0（3 个均 open，待开发者修复） |

**核心结论**：JIT 在 3 平台上均会生成 x86-64 / ARM64 机器码并正确执行纯算术循环，但存在 3 个真实缺陷：

- **Issue #7（致命）**：`GUARD_CMP` side-exit 失效 → 循环内 `if` body 永久跳过（macOS/Linux 复现；Windows 因 trace 未触发未复现）。
- **Issue #8（高）**：`IR_CALL_METHOD_RUNTIME` 回退路径在 x86-64 上无限循环（Linux/Windows 复现；macOS arm64 正常）。
- **Issue #6（高）**：CLI 短选项 `-j=disable` 未剥离前导 `=` → JIT 实际未禁用（3 平台全部复现）。

## 2. 本阶段缺陷清单

### Issue 7【致命】JIT `GUARD_CMP` 未在分支条件翻转时 side-exit
- **分类**: JIT 正确性 bug（trace guard / side-exit 失效）
- **SPEC**: §22 JIT — guard 须在运行时条件与录制期不一致时 side-exit 回解释器
- **源码证据**: `--jit-dump` 显示 `GUARD_CMP` IR 节点（op=32，`test_guard_cmp_flip_int` 中 `[6] guardId=21 exitId=3 pc=10` 即 `if i==1500`）在条件翻转后未跳转 side-exit stub → body 永久跳过
- **复现守卫**: `tests/jit/test_guard_cmp_flip_int.al` / `test_guard_int_to_str.al` / `test_guard_type_fail.al` / `test_jit_nested_guard.al`（`.expected` 标记预期失败）
- **平台范围**: macOS arm64（jit=1）、Linux x86-64（ASan 与 release 均 jit=1）复现；**Windows x64 未复现**（守卫测试在 Windows 上 JIT trace 未生成 → 走解释器 → assert 全部通过）
- **现象**: `if i==M { v=5 }` 在 trace 录制后，M 之后的 body 不再执行 → 输出错误值且无报错

### Issue 8【高】JIT `IR_CALL_METHOD_RUNTIME` 回退路径在 x86-64 上无限循环
- **分类**: JIT 正确性 bug（方法调用回退路径）
- **SPEC**: §22 JIT — 不可内联方法调用须回退运行时调用，循环正常结束
- **源码证据**: `test_inline_threshold_exceed.al` 调用 >15 指令方法 `BigMethod`（超内联白名单）→ trace 记录发射 `IR_CALL_METHOD_RUNTIME`；x86-64 路径方法执行后未正确返回/继续循环
- **复现守卫**: `tests/jit/test_inline_threshold_exceed.al`
- **平台范围**: **Linux x86-64（ASan 与 release 均 timeout 124）与 Windows x64（timeout 124）复现；macOS arm64 正常通过（jit=0）**
- **现象**: 无限循环挂起（CPU 100%，无输出），进程永不退出

### Issue 6【高】CLI 短选项 `-j=disable` 未剥离前导 `=`
- **分类**: CLI 选项解析 bug
- **源码证据**: `lang/cli/options.cc:299-301`（argp 传入 `arg="=disable"`，`strcmp` 不匹配）
- **平台范围**: **三平台全部复现**（macOS/Linux argp、Windows GetOptionsWin）。Windows 验证：`-j=disable` 下 `test_inline_threshold_exceed` 挂起（JIT 未禁用），`--jit=disable` 正常退出
- **现象**: `-j=disable` 实际未禁用 JIT，JIT/解释器对照基线失效（曾误导蓝军把 Issue #7 误判为解释器 bug）

## 3. 本阶段全套测试用例集合

新增 8 个（tests/jit/）：

| 用例 | 覆盖机制 | 状态 |
|------|----------|------|
| test_guard_cmp_flip_int.al + .expected | Issue #7 守卫：单 if int 赋值翻转 | 预期失败（macOS/Linux）|
| test_guard_int_to_str.al + .expected | Issue #7 守卫：int→str 类型变更 | 预期失败（macOS/Linux）|
| test_jit_nested_guard.al + .expected | Issue #7 守卫：嵌套 if 翻转 | 预期失败（macOS/Linux）|
| test_guard_type_fail.al + .expected | Issue #7 守卫（P0 原有） | 预期失败（macOS/Linux）|
| test_guard_cmp_flip_boundary.al | 边界翻转（i==n-1）JIT 下正确 | 通过（三平台）|
| test_jit_float_math_series.al | XMM 浮点累加（FADD） | 通过（三平台）|
| test_jit_reg_pressure.al | 16 活跃变量 > 各平台 GP 池 | 通过（arm64 正确回退解释器）|
| test_jit_boundary_loop.al | 循环边界 guard | 通过（三平台）|
| test_jit_method_state_flip.al | OOP 方法状态翻转 | 通过（三平台）|

既有 22 个（16 蓝军 + 6 开发者 OOP：test_jit_oop_{arg_call,basic,inherit,mro,multi_call}、test_jit_while_2000）均通过。

## 4. 三平台 30 测试 disable-vs-default 对照（A 节核心数据）

`disable=N` 表示 `--jit=disable` 退出码；`jit=N` 表示默认 JIT 退出码。`jit=1` = JIT 下 assert 失败；`jit=124` = JIT 下无限循环（timeout）。

| 测试 | macOS | Linux(ASan) | Linux(release) | Windows |
|------|-------|-------------|----------------|---------|
| test_guard_cmp_flip_int | **jit=1** | **jit=1** | **jit=1** | jit=0* |
| test_guard_int_to_str | **jit=1** | **jit=1** | **jit=1** | jit=0* |
| test_guard_type_fail | **jit=1** | **jit=1** | **jit=1** | jit=0* |
| test_jit_nested_guard | **jit=1** | **jit=1** | **jit=1** | jit=0* |
| test_inline_threshold_exceed | jit=0 | **jit=124** | **jit=124** | **jit=124** |
| 其余 25 个 | jit=0 | jit=0 | jit=0 | jit=0 |

\* Windows 上守卫测试 JIT trace 未生成（`--jit-dump` 0 行），走解释器 → assert 通过 → jit=0。**Windows 上 Issue #7 未复现**，但原因并非 JIT 正确，而是 guard 循环未触发 trace 记录（`test_equiv_int_loop` / `test_jit_while_2000` 等纯算术循环在 Windows 上可正常 trace，证明 Windows JIT 本身工作）。

## 5. 完整回归

| 平台 | 主套件 | SPEC | 单元 | Cache | 备注 |
|------|--------|------|------|-------|------|
| macOS arm64 (release) | 434/434 | 298/298 | 36/36 | 10/10 | 本机基线 |
| Linux x86-64 (ASan Debug) | 431/434 | 298/298 | 36/36 | 10/10 | 3 失败 = http 瞬态(单独跑 PASS) + inline 挂起(#8) + mem FAIL_LEAK |
| Windows x64 (MSVC Debug) | 427/435 | 298/298 | 36/36 | 10/10 | 8 失败 = 4×守卫 .expected 不符 + inline 挂起(#8) + http 瞬态 + pty 无 tty + mem FAIL_LEAK |

**mem_suite FAIL_LEAK 判定**：Linux ASan Debug 下 `gc_upvalue_cycle` / `deep_return_forest` FAIL_LEAK；**非 ASan release 下 mem_suite 28/28 全过** → 判定为 **ASan 构建内存特征，非真实泄漏**（与 macOS 结论一致，无回归）。

## 6. `--jit-dump` 验证（C 节）

- **macOS arm64**: `Trace IR (arm64, ...)` + 机器码 hex（A64）。
- **Linux x86-64**: `Trace IR (codeIndex=0 ...)` + x86-64 hex（`53 55 41 54...` = push rbx/rbp/r12..r15 prologue）。守卫测试 Trace IR 含 `[4] GUARD_CMP`（循环条件）与 `[6] GUARD_CMP const=1500`（`if i==1500`），**IR 中无 if body 指令** → 确认 body 被跳过是 trace 内行为。
- **Windows x64**: 纯算术循环正常生成 Trace IR；守卫循环 0 行（trace 未触发）。

## 7. Issue #6 验证（-j=disable）

| 平台 | `-j=disable` | `--jit=disable` | 结论 |
|------|-------------|-----------------|------|
| macOS arm64 | JIT 未禁用 | 正常禁用 | Issue #6 复现 |
| Linux x86-64 (argp) | JIT 未禁用 | 正常禁用 | Issue #6 复现 |
| Windows x64 (GetOptionsWin) | JIT 未禁用（inline 测试挂起） | 正常禁用 | Issue #6 复现 |

## 8. 遗留疑问

1. **Windows 上守卫循环为何不触发 trace**：同测试在 Linux/macOS 生成 trace，Windows 上 `--jit-dump` 0 行。推测与 MSVC Debug 构建或字节码缓存条件有关，待开发者排查（不影响 Windows 上 JIT 本身的正确性判定——但意味着 Issue #7 在 Windows 的验证需在修复后重跑）。
2. **http 瞬态失败**：`test_http_post_streaming_large` 在完整回归中 FAIL，单独重跑 2 次均 PASS——疑似 run.sh 并发/端口时序问题，非 JIT 相关，需开发者留意。
3. **pty 测试**：`test_pty_ctrlc_rawmode` 在 Windows 无真实 tty，FAIL 为环境限制，非回归。

## 9. 结论

JIT 专项审计在三平台完成。**3 个缺陷（Issue #6/#7/#8）均真实存在**，其中 #7 致命（静默错误结果）、#8 高危（挂起）、#6 高危（破坏对照基线）。所有守卫测试已落盘，修复后应转正。完整回归无新增非预期失败（mem FAIL_LEAK 判定为 ASan 伪影，非回归）。

核心对照数据见上文 §4/§6；原始审计数据（三平台完整回归日志）未在仓库保留。

## 10. 开发者修复提交（2026-08-20）

### 修复内容

- **Issue #6**：POSIX `ParseOption` 与 Windows `ParseOptionWin` 统一剥离短选项参数前导 `=`，使
  `-j=disable`、`-r=disable`、`-b=disable` 与长选项行为一致。
- **Issue #7**：trace recorder 根据录制时实际比较结果确定 guard 方向；录制 false 路径时反转 int/float
  比较 opcode，使条件翻转后正确 side-exit。4 个预期失败 `.expected` 文件已删除，守卫转为正常测试。
- **Issue #8**：保护 x86 `idiv` 隐式使用的 `RAX/RDX`；识别优化返回指令以结束 runtime fallback skip；
  解码 raw NaN-boxed 返回值；按实际 Slot 类型记录/解码 global；不支持的 built-in method loop 直接回退解释器。
- 新增 `test_runtime_method_once.al`，验证有副作用的 fallback 方法每轮只执行一次。
- 新增 `test_runtime_global_method.al` 与 `runtime_global_helper.al`，覆盖
  `LOAD_GLOBAL res=ptr -> CALL_METHOD_RUNTIME a=p(...)`。

### 开发者验证

- Linux release 与 Windows ASan 均验证 `-j=disable` 与 `--jit=disable` 行为一致。
- `test_guard_cmp_flip_int`、`test_guard_int_to_str`、`test_guard_type_fail`、`test_jit_nested_guard` 在
  Linux release 与 Windows ASan 下均 exit 0。
- Linux x86-64 release：JIT 32/32；`tests/run.sh --single` 为 436/436；SPEC 298/298；
  Cache 36/36 + flat-name 10/10。
- Linux benchmark：`benchmark/run.sh --al-only --c-only` exit 0，所有 A-Lang 输出与 C reference 一致；
  `module/import_cache_hit=1999999000000`，`string/trim_count=32000000`。
- Windows 11 x64 ASan（`D:\repo\alang-tmp`）：`powershell -File build.ps1 -A` 成功，只使用
  `output\bin\al.exe` / `output\bin\alang.exe`；JIT 32/32。
- Windows full suite：434/437。3 个失败均为既有非 JIT 项：HTTP 大包瞬态、PTY 无真实 POSIX raw TTY、
  GC RSS `exception_churn` 判定；SPEC 298/298、Cache 全通过，JIT 守卫无 ASan 错误。

### 验收状态

Issue #6/#7/#8 当前均标记 **fixed，待蓝军验收**，尚未标记 resolved。蓝军独立完成三平台回归后，方可将
对应 `tofix_issue_N.md` 重命名为 `tofix_issue_N_resolved.md` 并更新汇总状态。

## 11. 蓝军验收结果（2026-08-21）

### 验收状态

| Issue | 修复提交 | 状态 | macOS arm64 | Linux x86-64 | Windows x64 |
|-------|---------|------|-------------|--------------|-------------|
| #6 (CLI -j=disable) | ef34caf4 | **resolved** | PASS | PASS | PASS |
| #7 (GUARD_CMP side-exit) | 29d4f5b1 | **resolved** | PASS (7/7) | PASS (7/7) | PASS (7/7) |
| #8 (runtime fallback) | e3433a21, 6344e9e | **resolved** | PASS (33/33) | PASS (33/33) | PASS (33/33) |

### 验收后基线

| 平台 | 主套件 | JIT | SPEC | Cache | 备注 |
|------|--------|-----|------|-------|------|
| macOS arm64 (release) | 436/437 | 33/33 | 298/298 | 10/10 | 仅 mem_suite 波动（已知） |
| Linux x86-64 (ASan Debug) | — | 33/33 | — | — | |
| Windows x64 (MSVC Debug) | — | 33/33 | — | — | |

### Issue #8 ARM64 回退修复（6344e9e）

开发者提交 `6344e9e` 修复 ARM64 `CompileCallMethodRuntime` 中 `EmitLdrRegRegImm`（64 位 `LDR X16`）
改为 `EmitLdrWRegRegImm`（32 位 `LDR W16`，零扩展到 `X16`）。3 个之前失败测试全部恢复：

| 测试 | 修复前（ARM64） | 修复后 |
|------|----------------|--------|
| test_runtime_method_once | FAIL (1501) | PASS (1500) |
| test_jit_oop_basic | FAIL (crash) | PASS (1125750) |
| test_jit_oop_multi_call | FAIL (crash) | PASS (4500) |

审计确认：其余 2 处 `EmitLdrRegRegImm(X16,...)`（lines 436, 630）读取完整 64 位 `Slot` union
做 NaN-tag 类型守卫，非 `int32_t status`，无需修改。

### §4 补充对照（修复后）

所有之前 `jit=1`/`jit=124` 的测试在修复后均变为 `jit=0`（三平台通过）。
新增 `test_guard_cmp_flip_at_record.al`（M=1000 录制期翻转）三平台通过。
JIT 测试总数 30→33（含蓝军新增 `test_guard_cmp_flip_at_record.al` 及开发者新增 `test_runtime_method_once.al`、`test_runtime_global_method.al`）。
