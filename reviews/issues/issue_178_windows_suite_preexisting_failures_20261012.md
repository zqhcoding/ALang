# Issue #178: Windows 套件 4 项预存在失败（vm 拆分验证中发现，与重构无关）

- **分类**：Windows 平台运行时/测试基建（GC 陷阱模式、pty、watchdog、fs 终结器）
- **风险等级**：中（Windows 全量套件无法全绿，遮蔽未来回归信号）
- **日期**：2026-10-12
- **状态**：tofix（2026-12-30 审计方本轮未能完成验收，维持 tofix）
- **原状态记录**：tofix（2026-12-27 开发方实机复核：原四项在当前树 d14c45487 的 Windows 全量轮主轮与 GC 内存套件中全部通过，见文末复核节，待审计方验收。以下为历史记录——4 项中 3 项已在树内处置：readBytes 补齐、watchdog 平台化、
  反压守卫加 Windows SKIP 门，均待实机复核。剩余 fs_finalize 0xC0000409 与
  slab trap 两项待实机定位）
- **发现阶段**：vm 拆分重构的 Windows 验证（macOS→Windows git bundle 交付后）

## 现象

在 Windows 11 / MSVC 2022 (19.44, x64) 上运行 `tests/run.ps1 -fresh`（提交
ae0bdc498，vm 拆分 + LTO 修复之后），全量 3 轮 1135+1114+246 中 4 项失败。
将代码切回重构前基线 241d6985 逐一复测，4 项全部同样失败，均为预存在
平台缺陷，与本次重构无关：

| 测试 | 现象（旧基线复测证据） |
|---|---|
| `gc/mem_suite` | `fs_finalize` 工作负载 `FAIL_CRASH`，返回码 `-1073740791`（0xC0000409 fail-fast），新旧代码一致崩溃 |
| `gc/test_gc_slab_trap_churn.al` | 带 .env（`AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1`）新旧代码均 3/3 崩溃；不带 env 新旧均 PASS |
| `io/test_stdout_backpressure_pty_reader.al` | 旧代码即 `AttributeError: class 'object' has no method 'readBytes'`（Windows pty API 缺 readBytes） |
| `watchdog/test_watchdog_pool_wait_kill.al` | 旧代码即 FAIL（Windows 进程终止语义） |

stress 轮 246/246 全绿；macOS 同一提交全量 3 轮 1136+1115+247 全绿。

## 复现

```
# Windows（<checkout>，任意 2026-10 前后提交均可复现）
powershell -ExecutionPolicy Bypass -File tests\run.ps1 -fresh
# 单项：
set AL_SLAB_TRAP=1&& set AL_GC_THRESHOLD=1&& output\bin\al tests\gc\test_gc_slab_trap_churn.al
output\bin\al tests\io\test_stdout_backpressure_pty_reader.al
output\bin\al tests\watchdog\test_watchdog_pool_wait_kill.al
powershell -ExecutionPolicy Bypass -File tests\gc\mem_suite\run.ps1
```

## 根因方向

1. `fs_finalize` 0xC0000409：Windows 文件系统原生模块终结路径触发 fail-fast
   （栈缓冲区越界保护家族），需 minidump 或 WER 事件定位。
2. slab trap：AL_SLAB_TRAP 的 VirtualProtect 隔离/解除路径在 Windows
   页粒度/守护页语义下崩溃；崩溃点符号因 MSVC 增量链接漂移未定位
   （栈顶落在 GraphExecutor/LangFreeFunctionRef 邻域的旧符号名上）。
3. pty：Windows pty 层缺 `readBytes`，posix 模块在 Windows 实现的方法集合不全。
4. watchdog kill：Windows 无 SIGKILL 等价语义，池等待-终止测试需平台分支。

## 处置进度（2026-10-12，树内可做项）

| 项 | 处置 | 验证情况 |
|---|---|---|
| pty.readBytes 缺失 | Windows 侧补齐 `PtyReadBytes`（PtyReadPipe 直读 + 协程 worker 分派 + DA1 握手，长度感知保留内嵌 NUL；注册接口与 POSIX 侧对齐） | 待实机（macOS 不编译 Windows 侧实现，仅静态对齐） |
| watchdog `sleep` 缺失 | 测试子进程按平台分支（POSIX 用 `sleep`，Windows 用 `ping -n` 充当长任务） | macOS 双轮+stress 绿；Windows 待实机 |
| 反压守卫 Windows FAIL | 恢复 stdout-park 家族的 Windows SKIP 门（`SKIP (POSIX-only)`） | macOS 行为不变（全绿）；Windows 待实机 |
| mem_suite fs_finalize 0xC0000409 | 未动，待实机（minidump/WER 定位） | — |
| slab trap VirtualProtect 崩溃 | 未动，待实机 | — |

## 影响

Windows 全量套件持续存在固定的 4 项失败用例，后续回归（含本次 vm/core/ 拆分的
后续阶段）在 Windows 上的判别被这 4 项遮蔽。建议按上述 4 项分别登记修复，或在
run.ps1 中对平台不可用项做 SKIP 标注（参照 conpty/raw_mode 的先例）。

## 2026-12-27 实机复核（Windows 主机，树 d14c45487）

全量轮（`tests\run.ps1 -fresh`）主轮与 GC 内存套件中，原四项对应用例的现状：

| 测试 | 现状 |
|---|---|
| `gc/mem_suite` 的 `fs_finalize` 工作负载 | PASS（sawtooth peaks stable，growth=0kB/sample） |
| `gc/test_gc_slab_trap_churn.al` | PASS |
| `io/test_stdout_backpressure_pty_reader.al` | PASS |
| `watchdog/test_watchdog_pool_wait_kill.al` | PASS |

四项自 2026-10-12 立单以来由各修复批次陆续消除，没有逐一对应的修复提交；本单以本次
实机复核作为验收材料，状态转 tofix，待审计方验收。
