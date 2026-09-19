# Issue #74 — 上游提交破坏 Windows 构建：vm.cc 使用 POSIX STDOUT_FILENO/::write

- **分类**: 可移植性 / 构建断裂
- **日期**: 2026-09-18
- **状态**: **resolved**（2026-09-18 红方修复合入 21146039；2026-09-19 Windows 实机构建 RC=0 + 红方套件 909/909 + 蓝军复验守卫全过，见 tofix_issue_74_resolved.md）
- **风险等级**: 高（master 在 Windows x64/MSVC 完全无法编译，阻塞所有 Windows 验证）

## 现象

Windows 11 x64 + VS2022 MSVC 全量构建失败：

```
lang\c\vm\vm.cc(13107,27): error C2065: "STDOUT_FILENO" 未声明的标识符
    [D:\repo\alang-tmp\build\lang\c\vm\...]
```

## 复现路径

- Windows：`D:\repo\alang-tmp` 于 `origin/master`（ac8f8adac）执行 `build.ps1`
  → CMake 阶段通过，编译 `lang/c/vm/vm.cc` 失败，构建中止（Build failed for target: al）。

## SPEC/规则引用

- 跨平台构建契约（README/构建文档；此前阶段 Windows 一直全量可编译可运行）；
- AGENTS.md「Third-Party Vendor Code / 平台行为」约束下 impl 自身需保持三平台可构建。

## 源码证据

- 引入提交：`f935e324`（fix(vm): drain parked stdout writes in the stdout-writable
  callback，2026-09-17 23:15）；
- `lang/c/vm/vm.cc:13061`：`lang::WatchFd(eventLoop_, STDOUT_FILENO, ...)`；
- `lang/c/vm/vm.cc:13107`：`ssize_t n = ::write(STDOUT_FILENO, ...)` ——
  两处均为 POSIX 专有（MSVC 无 `STDOUT_FILENO`/`::write`）。

## 危害

master 自该提交起在 Windows 上不可编译，阶段 6 多平台验证与所有后续
Windows 回归全部被阻塞；同一系列（75fb806f/f935e324）的 kqueue/event
路径改动在 Windows 分支的等价性存疑，需红方自证。

## 修复方案建议

按既有平台分流惯例包 `#ifdef _WIN32`：Windows 分支用
`_fileno(stdout)` + `_write`（或 `GetStdHandle(STD_OUTPUT_HANDLE)` +
`WriteFile`），并确保 stdout-writable 事件在 Windows 事件后端的注册语义
与 POSIX 对齐；或暂回退该 drain 路径至平台中立的写法。修复后需在
Windows x64 实机全量构建 + 套件复跑（本单即回归门槛）。
