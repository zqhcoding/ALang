# tofix_issue_567 — Windows os spawn 助手调用点修复（#567）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_567_windows_os_spawn_receiver_break_20261224.md`

## 根因

见发现单。module API 重构把 os spawn 助手的对象参数改为 `void *` 并引入 `LangReceiverPtr`，
POSIX 分支调用点同步，Windows 分支的 8 个孪生调用点漏改。

## 修复内容

`modules/os/os_adapter_win.cc` 七处（SpawnWinWritePayload ×4、SpawnWinDrain ×2、
SpawnChildPid ×1）与 `modules/os/os_adapter.cc` Windows 专属区一处（OsWinProcIntAttr）改传
`LangReceiverPtr(api)`。全库扫描确认没有第二处同类漏改。

## 守卫

无新增守卫（编译期断裂；Windows 验证轮的构建 RC 即守卫）。

## 验证记录（2026-12-24）

- macOS 全量构建 RC=0（共享文件语法核验）。
- Windows：`8bb8bb90c` 验证轮 os 项目与全量构建 RC=0，后续项目的 Windows 专属代码同轮编译通过。同一修复已由上游以相同内容合入（8 处调用点改传 LangReceiverPtr）。

## 审计方验收记录（2026-12-30）

同 #564：Windows 构建主机在当前 HEAD 上构建通过，8 处修复站点读码成立。
