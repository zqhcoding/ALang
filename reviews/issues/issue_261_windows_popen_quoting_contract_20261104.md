#261 — [os/Windows·中高] os.popen 命令串经 cmd /c 展开时引号契约被破坏：带引号路径与 --code 串全部断裂（POSIX 语义不可移植，argv 数组 spawn 是可靠通道）

## 分类

- 类别：原生模块 os（popen Windows 实现的命令行引号契约）
- 风险：中高。凡是使用 popen 启动子进程、并携带含空格路径或带引号参数的 ALang 代码，在 Windows 上会静默失败，或者报出误导性的 cmd 错误；POSIX 上正常。跨平台应用一定会踩到。
- 日期：2026-11-04
- 状态: resolved。2026-11-07 审计方验收：Windows 主机上四个测试全部转绿，spawn argv 的对照结果在案。本机 os/functions 聚焦运行 76/76，连续 3 轮全绿，POSIX 侧零回归。


## 观测行为（实测，Windows 11 真机 / MSVC，HEAD `b56d00ab`）

四个测试在 Windows 主机矩阵中以同类形态失败，单独直接运行排查：

1. `tests/functions/test_dup_kwarg_error_prefix.al`：
   `os.popen("\"" + ALBIN + "\" --code \"Foo = function...\"", "r")`
   → cmd 报 `'output\bin\al.exe" --code "Foo' is not recognized as an internal or external command`。外层引号被 cmd /c 的首尾剥引号规则去掉。
2. `tests/graph/test_graph_nested_reject.al`：同类（`--code "graph..."`），`'output\bin\al.exe" --code "graph'` 处断裂，子进程输出为空，断言失败。
3. `tests/repl/test_repl_stdin_contract.al`：`os.popen("\"AL\" repl/repl.al < \"inputPath\"", "r")` → `The filename, directory name, or volume label syntax is incorrect.`，因为 `<` 重定向和带引号路径同时出现。这个 REPL /quit 契约测试在 Windows 上其实从未真正运行到 REPL。
4. `tests/logging/test_stream_target.al`：含空格的路径（`.tmp stream 8180/child.al`）、引号和重定向三者叠加，子进程没有任何输出产物。

对照用例：`tests/os/test_os_spawn_edges.al` 使用 `os.spawn([argv 数组])`（CreateProcessW 加 argv 拼接），在 Windows 主机全绿。argv 数组是不经过 shell 引号的可靠通道。

## 根因方向

- Windows popen 底层是 `_wpopen`，最终执行 `cmd.exe /c <command>`。cmd 对首尾引号有特殊剥除规则（要写成 `cmd /c ""a" "b""` 才能完整传递）。当前实现把用户的命令串原样交给 cmd，而 POSIX `/bin/sh -c` 的引号语义在 Windows 下不成立。
- 修复方向（三选一，建议 a）：
  a. 在实现层统一处理：os_adapter 的 popen Windows 分支检测到命令串第一个 token 带引号时，在外面包一对引号（`cmd /c ""..." ..."`）；或者在文档里明确定义 Windows popen 的引号契约，并为 `os.spawn(argv)` 提供 capture 输出通道；
  b. 在文档层说明：SPEC §12.3.9 写明 Windows popen 的引号限制，并指引使用 spawn argv；
  c. 迁移测试：四个测试改走 spawn argv 加管道读取。本单登记时保持原样作为证据，产品修复后回归转绿。

## 影响

- Windows 主机矩阵里这四个测试失败（dup_kwarg/graph_nested_reject/repl_stdin_contract/logging_stream_target），原因都是这个缺口。它们掩盖了 #254/#242 守卫在 Windows 的真实状态；
- 用户侧：Windows 上任何使用 popen 并带引号的代码都会踩到。

## 复现命令

```powershell
# Windows 主机（cmd）：以下任一测试直跑即报 cmd 引号断裂
output\bin\al.exe tests\functions\test_dup_kwarg_error_prefix.al
output\bin\al.exe tests\graph\test_graph_nested_reject.al
output\bin\al.exe tests\repl\test_repl_stdin_contract.al
output\bin\al.exe tests\logging\test_stream_target.al
# 对照（可靠通道）：
output\bin\al.exe tests\os\test_os_spawn_edges.al   # spawn argv 全绿
```
