# 567 — [构建/高] module API 重构批次的 Windows 编译断裂（os spawn 助手调用点漏改 8 处，LangSlot 无法转 void *）

- **分类**: 构建（原生模块适配器 MSVC 编译 / os spawn 助手）
- **风险**: 高（Windows 验证轮 os 项目编译失败，无法产出二进制；8 处调用点全部位于 Windows
  专属代码区，macOS 构建不覆盖，本机全绿不可见）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机，树 `f71c2e851` 验证轮，BUILD_RC=1）

该轮 CMake configure 通过（#564 的修复生效），失败推进到编译期。MSVC 报 8 个 C2664，全部
同一形态——重构后的 spawn 助手首个对象参数已是 `void *`，调用点仍在传 `LangSlot`：

- `modules/os/os_adapter_win.cc` 179、185、189、196：`SpawnWinWritePayload(LangModuleApi *,
  void *, const char *, size_t)` 的 4 个调用点（write 与 writeBytes 的新调用与恢复分支）。
- `modules/os/os_adapter_win.cc` 494、497：`SpawnWinDrain(LangModuleApi *, void *, bool)` 的
  read 与 readBytes 调用点。
- `modules/os/os_adapter_win.cc` 533：`SpawnChildPid(LangModuleApi *, void *)` 的 pid 调用点。
- `modules/os/os_adapter.cc` 2659（Windows 专属区）：`OsWinProcIntAttr(LangModuleApi *,
  void *, const char *, long)` 的 `OsSpawnProcessPidWin` 调用点。

## 根因

module API 重构把 spawn 助手的对象参数从 `LangSlot` 改为 `void *`，并引入 `LangReceiverPtr`
作为取接收者对象指针的规范入口。POSIX 分支的调用点已同步（os_adapter.cc 1735 起
`SpawnWritePayload(api, LangReceiverPtr(api), ...)`），Windows 分支的孪生调用点漏改。os 项目
编译失败后构建即停，后续项目的 Windows 专属代码尚未编译，修复以整轮构建 RC 为准。

## 修复

8 处调用点改传 `LangReceiverPtr(api)`，与同文件 `SpawnProbeExit` 及 POSIX 分支的既有形态
一致。全库扫描确认没有第二处把 `api->Receiver(api)` 传给 `void *` 形参助手的调用点。

## 复现命令

Windows 主机：`powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1`（os 项目
C2664）。

## 验证

macOS 全量构建 RC=0（共享文件语法核验；8 处修复均在 Windows 专属区，macOS 不编译）；Windows
以修复后验证轮构建 RC=0 为准（随后补记）。
