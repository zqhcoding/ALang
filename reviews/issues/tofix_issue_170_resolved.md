# tofix_issue_170 — 波次 POSIX 专属代码致 MSVC 构建断裂

- **修复提交**: 1ff8d2f
- **根因**: 波次三处 POSIX 调用无 _WIN32 分流/空桩：RestoreStdoutAtExit fcntl/write、RegisterSignalAltStack 调用点（crash_stack.h Windows 全空）、CrashDumpMemory 引用（crash_dump.cc Windows 桩缺）
- **修复**: RestoreStdoutAtExit 平台分流（Windows 臂 flag 复位+清账）+ crash_stack.h 空桩 + crash_dump.cc 桩补齐
- **红方验证**: win-host（Win11/MSVC）build.ps1 三连断→RC=0（al.exe+modules）
- **蓝军验收（2026-10-10）**: win-host 构建 RC=0 + macOS 全量 1130/1114/247 绿 + benchmark 带内；蓝军 W1 步骤发现，红蓝兼任修复
