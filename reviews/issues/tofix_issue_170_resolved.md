# tofix_issue_170: 该批 POSIX 专属代码导致 MSVC 构建断裂

- **修复提交**: 1ff8d2f
- **根因**: 该批次改动中三处 POSIX 调用没有 _WIN32 分支或空桩：RestoreStdoutAtExit 的
  fcntl/write、RegisterSignalAltStack 调用点（crash_stack.h 在 Windows 下全为空）、
  CrashDumpMemory 引用（crash_dump.cc 的 Windows 桩缺失）
- **修复**: RestoreStdoutAtExit 做平台分支（Windows 一侧复位 flag 并把相关状态清零）+
  crash_stack.h 空桩 + crash_dump.cc 补齐桩
- **开发方验证**: win-host（Win11/MSVC）build.ps1 从连续三次构建失败恢复到 RC=0（al.exe+modules）
- **审计方验收（2026-10-10）**: win-host 构建 RC=0；macOS 全量 1130/1114/247 全部通过；
  benchmark 落在基线区间内。该问题由审计方 W1 步骤发现，红蓝兼任修复
