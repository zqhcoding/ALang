# tofix_issue_261: Windows popen/system 命令串经 cmd /c 展开时引号契约失守

- **状态**: tofix（2026-11-04 修复合入，Windows 主机四个用例转绿，待审计方验收）
- **登记日期**: 2026-11-04
- **关联**: `issue_261_windows_popen_quoting_contract_20261104.md`；四个用例：
  `tests/functions/test_dup_kwarg_error_prefix.al`、`tests/graph/test_graph_nested_reject.al`、
  `tests/repl/test_repl_stdin_contract.al`、`tests/logging/test_stream_target.al`

## 根因

`cmd /c <命令串>` 对首尾引号有剥除规则：仅当「恰好两个引号 + 无特殊字符 + 中间
有空白 + 引号内是可执行文件名」时引号才保留，否则剥掉第一个和最后一个引号。
以带引号可执行路径开头的命令串（`"al.exe" --code "..."`、带空格路径 + 重定向三
重叠加）引号总数达到 4 个以上，落入剥除分支，外层引号被剥掉，cmd 报
`'al.exe" --code "...' is not recognized` 或 `The filename, directory name, or
volume label syntax is incorrect.`。POSIX `/bin/sh -c` 语义不受影响，
跨平台应用会在 Windows 直接踩到这个坑。

四个用例中三个走 `os.popen`（`_wpopen` → `cmd /c`），`test_stream_target` 走
`os.system`（CRT `system()` 同样经 `cmd /c`），是同一契约的第四条通道。

## 修复（方案 a+b）

`modules/os/os_adapter.cc`：
- `PopenCmdForCmd`（宽字符，popen/popenBytes 的 4 处 `_wpopen` 站点）与
  `SystemCmdForCmd`（窄字符，system 的同步/异步 2 处 `system()` 站点）：命令串
  首 token 带引号时外包一对引号（cmd 剥除的是新增的那一对，原串逐字传递）；
  对已双引号包裹的命令幂等；无前导引号的命令不变；POSIX 分支零触碰。
- 引号插入是纯 ASCII，UTF-8 命令字节不受影响（宽字符路径本就经 `U8ToWide`）。

`SPEC_zh.md`/`SPEC_en.md` §12.3.9 popen 边界情形补「Windows 引号契约」条目：
归一行为、已双引号幂等，并列出 `os.spawn(argv)` 结构化参数对照通道（argv 数组不经
cmd 展开）。

## 验证（Windows 实机 11 / MSVC 实机）

- 四个用例直跑：`test_dup_kwarg_error_prefix` PASS、`test_graph_nested_reject` PASS、
  `test_repl_stdin_contract` PASS、`test_stream_target` PASS（os.system 通道）；
- 对照通道 `tests/os/test_os_spawn_edges.al`（spawn argv）PASS 不回归；
- 聚焦套件 `-Only os,logging,repl,graph`：34/34 ×3 轮全绿；
- 本机（POSIX）`--only os,functions` 76/76 ×2（_WIN32 块不编译，零影响）；
- #254/#242 守卫被本缺口遮蔽的 Windows 真实状态，随这四个用例转绿一并解除。
