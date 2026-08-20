# Issue 8 — JIT `IR_CALL_METHOD_RUNTIME` 回退路径在 x86-64 上无限循环（macOS arm64 正常）

- **问题编号**: 8
- **问题分类**: JIT 正确性 bug（trace 回退路径 / 方法调用）
- **风险等级**: **高**——循环内调用超过内联白名单（>15 指令）的方法时，JIT 回退到 `IR_CALL_METHOD_RUNTIME`，在 x86-64（Linux / Windows）上死循环（CPU 100%，无输出），进程永不退出。程序不会报错，仅表现为挂起。
- **日期**: 2026-08-20
- **状态**: **open**（修复方案待定；蓝军已定位到 `IR_CALL_METHOD_RUNTIME` 路径）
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