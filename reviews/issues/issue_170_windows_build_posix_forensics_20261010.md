# #170: [portability/build] 阶段 8 一批提交中的三处 POSIX 专属代码导致 MSVC 构建断裂

- **分类**: 可移植性（Windows 构建断裂）
- **风险**: 高（master 在 Windows 无法编译，阻断 win-host 全部门禁）
- **日期**: 2026-10-10
- **状态**: resolved（2026-10-10 审计方验收通过：修复 `1ff8d2f`，win-host MSVC build.ps1 RC=0 + macOS 全量 1130/1114/247 绿 + benchmark 带内；win-host 全量套件门禁见 stage8_report.md §4.5）
- **发现者**: 审计方（win-host 实机门禁 W1 步骤，阶段 8 审计）

## 现象

HEAD `ce7def03` 在 win-host（Win11/MSVC）上 `build.ps1` 连续报三处编译错误，由同一批提交引入，三处彼此独立：

1. `vm.cc(16561)` `error C2065/C3861`: `fcntl/F_GETFL/F_SETFL/O_NONBLOCK` 未声明。提交 `df6cdf25`（stdout 退出冲刷、恢复阻塞模式，#162 修复）把 POSIX 调用写在没有平台守卫的 `RestoreStdoutAtExit` 共享路径上；同函数尾部的 `::write(STDOUT_FILENO)` 排空循环也一起报错。
2. `vm.cc(5704/8586)` `error C2039`: `RegisterSignalAltStack` 不是 `lang` 成员。提交 `e193a186`（备用信号栈现场排查，#165 修复）新增了无条件调用点，而 `crash_stack.h` 在 `_WIN32` 下整体为空（没有空桩）。
3. `LNK2019`: `lang::vm::CrashDumpMemory` 未解析。提交 `113000a9`（slab pop 时链接腐坏抓捕）的 `BustPopLinkage` 新增了对该符号的引用，而 `crash_dump.cc` 的 `_WIN32` no-op 桩节缺少此函数。

三处属于同一类问题：这批修复新增了 POSIX 专属的现场排查与恢复代码，没有按 #74（`f935e324`）的先例补 `_WIN32` 分流或空桩。

## 修复（`1ff8d2f`，执行者红蓝兼任）

1. `RestoreStdoutAtExit` 增加平台分流：`_WIN32` 一侧的协作停车与 O_NONBLOCK 标志翻转从未发生（blocked 集合始终为空，flag 始终为 false），因此只复位标志并清空记账状态；POSIX 一侧行为不变。
2. `crash_stack.h` 的 `#else` 节补上 `RegisterSignalAltStack()` 空桩（对齐 529f1a35 的 crash_dump dirent 先例），三处线程序言调用点即可无条件编译。
3. `crash_dump.cc` 的 Windows 桩节补上 `CrashDumpMemory` no-op。

## 验证

- win-host（Win11/MSVC）: `build.ps1` RC=0（al.exe + modules，2026-10-10 14:47）。
- macOS: 全量套件 1130/1130 + 1114/1114 + 247/247 全部通过（从套件断点续跑复验
  `ut/http_serve`）；benchmark 结果与 2026-10-10 基线区间一致（class_instantiate
  491/489、method_dispatch 22/20、char_at 1217/1247、gc_pause 103/101）。
- 语义面：Windows 上 `stdoutNonblocking_` 始终为 false（写入路径在 `_WIN32` 分支
  提前返回，不进入 POSIX 翻转分支），被守卫的代码块不可达，行为无变化。

## 教训（流程）

一批提交内新增 POSIX API 调用点时，必须同步检查 `_WIN32` 编译面（写作路径/桩节/
头文件守卫三处）；win-host 构建应作为每批提交的门禁，而不是常规收尾步骤。
