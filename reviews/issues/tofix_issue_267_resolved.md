# tofix_issue_267 — als Windows stdio：非管道句柄的 WaitReadable 修复（#267）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_267_lsp_windows_build_stdio_20261105.md`

## 根因回顾

`lang/lsp/server.cc` 的 `WaitReadable` Windows 分支用 `PeekNamedPipe` 轮询 fd 0 的句柄。
`PeekNamedPipe` 只对管道对象成立：`< 文件` 重定向（磁盘句柄）、控制台、NUL 上必然失败，
`Run` 循环每 200ms 超时后继续轮询，永不读取、永不退出。

## 修复内容

- `WaitReadable`：句柄无效返回 false；`GetFileType` 非 `FILE_TYPE_PIPE` 的句柄直接报告
  可读——磁盘文件与字符设备/NUL 上的读立即返回数据或 EOF，永不阻塞，EOF 经
  `ReadMessage` 的既有契约映射为服务端正常退出（返回 0）。管道句柄保持 PeekNamedPipe
  轮询不变。

## 守卫

`tests/lsp/test_lsp_stdin_file_redirect.al`（三平台）：`als < init.txt`（Windows 经
`cmd /c`、POSIX 经 `sh -c`）必须在预算内退出、按帧返回带请求 id 的 initialize 响应、
stderr 无协议错误。修复前在 Windows 上零输出挂死到预算超时。

## 验证（2026-12-28，Windows 主机）

- 探针：管道对 initialize 6 秒内响应（927 字节）、更正帧长的 `exit` 通知后退出、
  `< 文件` 响应后按 EOF 退出。
- `tests\run.ps1 -Only lsp`：三轮 20/20 全部通过，rc=0。

## 审计方验收记录（2026-12-30）

守卫 `tests/lsp/test_lsp_stdin_file_redirect.al` 在默认、单 worker、强制并行、stress 四种调度模式下通过；Windows 控制台 stdin 形态以开发方实机记录为准。
