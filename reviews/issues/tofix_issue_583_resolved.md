# tofix_issue_583 — Windows os 适配器头文件包含 windows.h，作业对象函数为外部链接（#583）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_583_windows_msvc_os_adapter_handle_build_break_20261230.md`

## 根因

`modules/os/os_adapter.h` 在 `_WIN32` 块里声明 `HANDLE OsWinCreateKillOnCloseJob(HANDLE process)`，但该头文件只包含
`lang_module.h` 与标准库头，`HANDLE` 未定义。`modules/os/os_adapter.cc` 以 `static HANDLE OsWinCreateKillOnCloseJob(HANDLE process);`
前置声明该函数，定义因此具有内部链接，`os_adapter_win.cc` 的调用无法解析。

## 修复内容

- `modules/os/os_adapter.h` 的 `_WIN32` 块内包含 `<windows.h>`。
- 删除 `modules/os/os_adapter.cc` 中的 `static` 前置声明，定义与头文件声明同为外部链接。

## 守卫

Windows 构建返回码（编译期断裂无法写成仓库内用例）。验收标准中的 `tests/os/test_os_group_reclaim.al` 与
`tests/os/test_os_spawn_edges.al` 在 Windows 上复跑。

## 验证记录

Windows 构建主机上的全量与增量构建结果见本单末尾的验证记录。

## 审计方验收记录（2027-01-02）

Windows x64 构建主机上 `build.ps1 -i` 在本轮审计中三次增量构建都成功。修复经代码审读确认：os 适配器头文件包含 `windows.h`，
作业对象函数为外部链接。守卫 `tests/os/test_os_group_reclaim.al` 与 `test_os_spawn_edges.al` 在三平台套件运行的每一轮通过。
