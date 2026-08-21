# Issue 8 — JIT `IR_CALL_METHOD_RUNTIME` 回退路径在 x86-64 上无限循环（macOS arm64 正常）

- **问题编号**: 8
- **问题分类**: JIT 正确性 bug（trace 回退路径 / 方法调用）
- **风险等级**: **高**——循环内调用超过内联白名单（>15 指令）的方法时，JIT 回退到 `IR_CALL_METHOD_RUNTIME`，在 x86-64（Linux / Windows）上死循环（CPU 100%，无输出），进程永不退出。程序不会报错，仅表现为挂起。
- **日期**: 2026-08-20
- **状态**: **resolved**（2026-08-21 三平台验收通过，6344e9e 修复 ARM64 status 读取）
- **来源**: Stage 2 跨平台审计（Linux x86-64 运行 30 个 JIT 测试的 disable-vs-default 对照时发现）——`tests/jit/test_inline_threshold_exceed.al` 在 Linux/Windows 上 JIT 模式无限循环，macOS arm64 正常通过。

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §22 JIT：不可内联的方法调用须回退运行时调用（`IR_CALL_METHOD_RUNTIME`），方法执行完后返回 trace 循环继续。循环必须正常结束并产出正确结果。
- `--jit=disable`（解释器）下该测试正确输出（201750）并退出 0，证明语义正确，bug 在 JIT 回退路径。

## 实际实现源码证据（JIT dump）

- 测试 `test_inline_threshold_exceed.al`：循环 `while i < 1500 { sum = sum + c.BigMethod(i % 10) }`，`BigMethod` 含 15 条加法 + return，共 16+ 条指令，**超过内联白名单上限（15）**，故 trace 记录时对该调用发射 `IR_CALL_METHOD_RUNTIME`（`trace_compiler.cc` / `trace_compiler_arm64.cc` 中 `IR_CALL_METHOD_RUNTIME` 分支）。
- macOS arm64：该测试通过（jit=0），说明 ARM64 的 `IR_CALL_METHOD_RUNTIME` 路径正确（方法执行后 side-exit 回 loop start，evict trace，由解释器续跑）。
- Linux x86-64 与 Windows x64：JIT 模式下**永不退出**（`timeout 20` 返回 124），无任何输出。

## 根因定位（待开发者确认）

- 差异仅在 x86-64（`trace_compiler.cc`）与 ARM64（`trace_compiler_arm64.cc`）的 `IR_CALL_METHOD_RUNTIME` 发射/返回路径。
- 怀疑点：x86-64 上方法执行完成后的返回地址/栈状态恢复错误，导致控制流回到 trace 内死循环（不 side-exit 到 loop start），或 side-exit 目标 pc 回填错误。
- 需检查 `trace_compiler.cc` 中 `IR_CALL_METHOD_RUNTIME` 的机器码发射：方法调用后的返回路径、寄存器/栈平衡、以及返回后是否跳到 loopStartPc 而非自身指令。

## 开发者确认的真实根因（2026-08-20）

原始复现把挂起归因于 `IR_CALL_METHOD_RUNTIME` 返回路径，但 release dump/perf 证明存在多个叠加缺陷：

1. x86-64 `CompileDivInt` / `CompileModInt` 使用隐式 `RAX:RDX` 执行 `idiv`，却没有保护仍然活跃的
   `RAX`/`RDX` SSA 值。原测试的第二个 `expected` 循环在 `% 10` 后错误地递增商而不是原循环变量，最终
   固定在 1，形成无限循环。
2. runtime fallback 设置 `inlineSkipDepth_` 后，只识别 `Inst_ReturnVal`。编译器实际将常见返回优化为
   `Inst_LoadLocalReturn` / `Inst_BinaryAddReturn` / `Inst_LoadAttrReturn`，导致 skip depth 不归零，caller trace
   在 runtime call 后被截断。
3. `JitCallMethodRuntime` 返回 raw NaN-boxed `Slot::data_`，x86-64/ARM64 后端此前直接把它当未装箱 int 使用。
4. `IR_LOAD_GLOBAL` 把所有全局值硬编码为 `IR_INT`。导入模块对象因此以 NaN-boxed int 进入
   `CALL_METHOD_RUNTIME`，release benchmark `module/import_cache_hit` 会 SIGSEGV。
5. string/container built-in method 不适用于 class-only `JitCallMethodRuntime`。错误录制会不断失败、side-exit、
   重新变热并重复编译，造成 `string/trim_count` 极端慢/超时。

修复内容：

- x86-64 div/mod 保存并恢复 `RAX`、`RDX`、`R11`，从稳定 spill slot 重载操作数并保留目标结果；
- fallback skip 识别全部优化返回指令，caller trace 可继续记录 result/store/increment/backedge；
- x86-64 与 ARM64 对 runtime call 的 raw int result 对称解码；
- `IR_LOAD_GLOBAL` 按实际 Slot 类型记录 int/float/bool/object，并在两后端正确解码；未知类型放弃 trace；
- 仅已解析到 class method table 的对象允许进入 runtime fallback，string/container built-in 直接标记 loop
  不可 trace；
- 新增 `test_runtime_method_once.al`，验证有副作用的方法每次循环只执行一次；
- 新增 `test_runtime_global_method.al` + `runtime_global_helper.al`，覆盖
  `LOAD_GLOBAL res=ptr -> CALL_METHOD_RUNTIME a=p(...)`。

## 复现实验（2026-08-20）

**最小复现**：`tests/jit/test_inline_threshold_exceed.al`（本测试即最小复现）。

| 平台 | 模式 | 行为 | 结果 |
|------|------|------|------|
| macOS arm64 (release) | default JIT | 正确输出 201750, exit 0 | ✓ |
| macOS arm64 (release) | --jit=disable | 正确输出 201750, exit 0 | ✓ |
| Linux x86-64 (ASan Debug, output/bin/al) | default JIT | 无限循环, timeout 124 | ✗ |
| Linux x86-64 (release, build_rel/bin/al) | default JIT | 无限循环, timeout 124 | ✗ **（非 ASan 也复现）** |
| Windows x64 (MSVC Debug) | default JIT | 无限循环, timeout 124 | ✗ |

非 ASan release 同样复现，排除 ASan 干扰；证明是 **x86-64 平台真实 JIT 缺陷**。

## 危害与现象

- 循环内调用大型方法（>15 指令）→ JIT 无限循环挂起，无报错，进程需外部 kill。
- 与 Issue #6（`-j=disable` 失效）叠加会更难排查：用户无法用 CLI 关闭 JIT 绕开。
- 相比 Issue #7（结果错误但能退出），此 bug 直接挂死，运维影响更大。

## 修复方案（蓝军定位，待开发者实现）

1. 审查 `trace_compiler.cc`（x86-64）的 `IR_CALL_METHOD_RUNTIME` 发射逻辑，与 `trace_compiler_arm64.cc` 的 ARM64 版本对照。
2. 确认方法调用返回后的控制流：应 side-exit 回 loop start（evict trace）或正确继续 trace；检查 x86-64 上是否错误地跳回被调用指令形成死循环。
3. 修复后用 `tests/jit/test_inline_threshold_exceed.al` 在 Linux/Windows 回归（当前预期失败/挂起，修复后应通过）。

## 复现测试用例

`tests/jit/test_inline_threshold_exceed.al` 即守卫用例。当前在 Linux/Windows 上 JIT 模式挂起（timeout 124），在 macOS arm64 上通过——修复后三平台应全部通过。

## 备注

- 蓝军已按纪律不改 ALang 实现；定位到 `IR_CALL_METHOD_RUNTIME` 回退路径级别，具体修复行待开发者。
- 该测试在 macOS arm64 上通过、x86-64 挂起，是**平台相关的 JIT 缺陷**，与 Issue #7（三平台一致的 guard 缺陷）性质不同。
- 测试以 `timeout 60` 守护防止在 CI 上挂死整个套件。

## 开发者验证（2026-08-20）

- Linux release：32 个 `tests/jit/test_*.al` 全部通过；原始用例输出 `201750`。
- Windows 11 ASan：`build.ps1 -A` 成功并收集到 `output/bin`；32 个 JIT 用例全部通过。
- Windows dump 确认 `test_runtime_method_once.al` 包含 `CALL_METHOD_RUNTIME`；Linux dump 确认跨模块守卫包含
  `LOAD_GLOBAL res=ptr` 与 `CALL_METHOD_RUNTIME a=p(...)`。
- `benchmark/run.sh --al-only --c-only` 完整通过，所有 A-Lang 输出与 C reference 一致；
  `module/import_cache_hit` 输出 `1999999000000`，`string/trim_count` 输出 `32000000`。
- 状态更新为 resolved；蓝军三平台验收通过（2026-08-21）。

## 蓝军验收（2026-08-21，macOS arm64 Apple M4）

**结论：resolved — x86-64 修复确认，ARM64 回退已修复（6344e9e），三平台验收通过。**

### 通过项

- `test_inline_threshold_exceed.al`：exit=0, sum=201750（原始 x86 挂起在 ARM64 本就不复现，通过）
- `test_runtime_global_method.al`：exit=0, result=1305750（跨模块 global object 守卫通过）
- Issue #6（`-j=disable` 等价性）macOS 验收通过
- Issue #7（6 个 guard 测试 + M=1000 录制期翻转新测试）macOS 验收通过

### 失败项：`test_runtime_method_once.al` ARM64 回退

- JIT 模式 `counter.value == 1501`（预期 1500），解释器模式正确（1500）
- `sum == 186750` 两模式均正确（副作用被重复但返回值只加一次）
- 方法在 i=1001（JIT 首次迭代）被调用两次：一次 JIT `CALL_METHOD_RUNTIME`，一次解释器 side-exit 重跑

### 根因：ARM64 64 位 status 读取 bug

`JitCallMethodRuntime` 写 `int32_t *status = 0`（4 字节），但
`TraceCompilerArm64::CompileCallMethodRuntime`（trace_compiler_arm64.cc:978）用
`EmitLdrRegRegImm`（`kLdrX = 0xF9400000`，64 位 `LDR X16`）读取 8 字节。高 4 字节是
未初始化栈垃圾，64 位 `CMP X16, 0` 永远 != 0，`Bcond COND_NE` 总是跳转 side-exit。

x86-64 用 `EmitCmpDwordMemImm`（32 位 DWORD 比较）所以不受影响。

### 影响范围

- 仅 ARM64：任何 JIT 循环中 `CALL_METHOD_RUNTIME` 调用的方法有副作用时，副作用在首次
  JIT 迭代被重复执行；trace 被立即驱逐，性能退化为解释器
- x86-64（Linux、Windows）不受影响
- 详细分析见 `tofix_issue_8_resolved.md`

## 蓝军验收结果（2026-08-21 三平台）

| 平台 | JIT 套件 | 主套件 | Benchmark 正确性 | 备注 |
|------|---------|--------|-----------------|------|
| macOS arm64 | 33/33 | 436/437 | 全过 | 6344e9e 修复 ARM64 status 读取（LDR X16→LDR W16） |
| Linux x86-64 | 33/33 | — | — | x86-64 本身不受影响 |
| Windows x64 | 33/33 | — | — | x86-64 本身不受影响 |

**ARM64 回退修复**：`EmitLdrWRegRegImm`（kLdrW=0xB9400000，4 字节 `LDR Wt`）零扩展到 `Xt`，
现有 64 位 `CMP X16,#0` 保持正确。审计确认其余 2 处 `EmitLdrRegRegImm(X16,...)` 读取完整
64 位 `Slot` union 做 NaN-tag 比较，非 `int32_t` status，无需修改。
