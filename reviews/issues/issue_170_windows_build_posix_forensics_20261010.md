# #170 — [portability/build] 阶段 8 波次三处 POSIX 专属代码致 MSVC 构建断裂

- **分类**: 可移植性（Windows 构建断裂）
- **风险**: 高（master 在 Windows 无法编译，阻断 win-host 全部门禁）
- **日期**: 2026-10-10
- **状态**: resolved（2026-10-10 蓝军验收通过：修复 `1ff8d2f`，win-host MSVC build.ps1 RC=0 + macOS 全量 1130/1114/247 绿 + benchmark 带内；win-host 全量套件门禁见 stage8_report.md §4.5）
- **发现者**: 蓝军（win-host 实机门禁 W1 步骤，阶段 8 审计）

## 现象

HEAD `ce7def03` 在 win-host（Win11/MSVC）`build.ps1` 三连断，同一波次引入、三处独立：

1. `vm.cc(16561)` `error C2065/C3861`: `fcntl/F_GETFL/F_SETFL/O_NONBLOCK` 未声明——
   `df6cdf25`（stdout 退出冲刷/翻回阻塞，#162 修复）把 POSIX 调用写在无平台守卫的
   `RestoreStdoutAtExit` 共享路径上；同函数尾部 `::write(STDOUT_FILENO)` 排空环同断。
2. `vm.cc(5704/8586)` `error C2039`: `RegisterSignalAltStack` 不是 `lang` 成员——
   `e193a186`（备用信号栈取证，#165 修复）新增无条件调用点，而 `crash_stack.h`
   在 `_WIN32` 下整体为空（无空桩）。
3. `LNK2019`: `lang::vm::CrashDumpMemory` 未解析——`113000a9`（slab pop 时链接腐坏
   抓捕）的 `BustPopLinkage` 新增对该符号的引用，而 `crash_dump.cc` 的 `_WIN32`
   no-op 桩节缺此函数。

三处同族：波次修复新增 POSIX 专属取证/恢复代码，未按 #74（`f935e324`）先例
补 `_WIN32` 分流或空桩。

## 修复（`1ff8d2f`，执行者红蓝兼任）

1. `RestoreStdoutAtExit` 平台分流：`_WIN32` 臂上协作停车与 O_NONBLOCK 翻转
   从未发生（blocked 恒空、flag 恒 false），仅复位标志 + 清账；POSIX 臂原样。
2. `crash_stack.h` `#else` 节补 `RegisterSignalAltStack()` 空桩（对齐 529f1a35
   crash_dump dirent 先例），三处线程序言调用点无条件可编。
3. `crash_dump.cc` Windows 桩节补 `CrashDumpMemory` no-op。

## 验证

- win-host（Win11/MSVC）: `build.ps1` RC=0（al.exe + modules，2026-10-10 14:47）。
- macOS: 全量套件 1130/1130 + 1114/1114 + 247/247 全绿（套件断点续跑复验
  `ut/http_serve`）；benchmark 与 2026-10-10 基线带一致（class_instantiate
  491/489、method_dispatch 22/20、char_at 1217/1247、gc_pause 103/101）。
- 语义面：Windows 上 `stdoutNonblocking_` 恒 false（写作路径 `_WIN32` 臂
  提前返回，不进 POSIX 翻转分支），被守卫块不可达，行为无变化。

## 教训（流程）

波次内新增 POSIX API 调用点时必须同步核 `_WIN32` 编译面（写作路径/桩节/
头文件守卫三处），win-host 构建应作为波次门禁而非常规收尾。
