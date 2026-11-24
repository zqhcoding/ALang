#261 — [os/Windows·中高] os.popen 命令串经 cmd /c 展开时引号契约失守：带引号路径/--code 串全部断裂（POSIX 语义不可移植），argv 数组 spawn 是可靠通道

## 分类

- 类别：原生模块 os（popen Windows 实现的命令行引号契约）
- 风险：中高（凡用 popen 拉子进程并携带带空格路径或带引号参数的 ALang 代码，Windows 上静默失败或报误导性 cmd 错误；POSIX 上正常——跨平台应用直接踩）
- 日期：2026-11-04
- **状态**: resolved（2026-11-07 蓝军验收：Windows 主机四脸转绿 + spawn argv 对照在案；本机 os/functions 聚焦 76/76 ×3 全绿零 POSIX 回归）


## 观测行为（实测，Windows 实机 11 / MSVC，HEAD `b56d00ab`）

四个测试在 Windows 主机矩阵中以同族形态失败，直跑取证：

1. `tests/functions/test_dup_kwarg_error_prefix.al`：
   `os.popen("\"" + ALBIN + "\" --code \"Foo = function...\"", "r")`
   → cmd 报 `'output\bin\al.exe" --code "Foo' is not recognized as an internal or external command`——外层引号被 cmd /c 的首尾剥引号规则撕掉。
2. `tests/graph/test_graph_nested_reject.al`：同族（`--code "graph..."`），`'output\bin\al.exe" --code "graph'` 断裂 → 子进程空输出 → 断言失败。
3. `tests/repl/test_repl_stdin_contract.al`：`os.popen("\"AL\" repl/repl.al < \"inputPath\"", "r")` → `The filename, directory name, or volume label syntax is incorrect.`（`<` 重定向 + 引号路径同场）→ REPL /quit 契约测试在 Windows 上从未真正执行到 REPL。
4. `tests/logging/test_stream_target.al`：**空格路径**（`.tmp stream 8180/child.al`）+ 引号 + 重定向三重叠加 → 子进程无输出产物。

对照面：`tests/os/test_os_spawn_edges.al` 用 `os.spawn([argv 数组])`（CreateProcessW + argv 拼接）在 Windows 主机全绿——argv 数组是免 shell 引号的可靠通道。

## 根因方向

- Windows popen 底层 `_wpopen` → `cmd.exe /c <command>`：cmd 对首尾引号有特殊剥除规则（`cmd /c ""a" "b""` 才能完整传递）；当前实现把用户的命令串原样交给 cmd，POSIX `/bin/sh -c` 引号语义在 Windows 下不成立。
- 修复方向（三选一，建议 a）：
  a. **实现层归一**：os_adapter 的 popen Windows 臂检测命令串首个 token 带引号时外包一对引号（`cmd /c ""..." ..."`），或在文档明确定义 Windows popen 的引号契约并给 `os.spawn(argv)` 铺 capture 输出通道；
  b. 文档层：SPEC §12.3.9 明示 Windows popen 的引号限制 + 指引 spawn argv；
  c. 测试层迁移：四个测试改走 spawn argv + 管道读（本单立案时保持原样作证据，产品修复后回归转绿）。

## 影响

- Windows 主机矩阵四张测试红（dup_kwarg/graph_nested_reject/repl_stdin_contract/logging_stream_target）均为本缺口遮蔽，**掩盖了 #254/#242 守卫在 Windows 的真实状态**；
- 用户域：任何 Windows 上的 popen 使用者带引号即踩。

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
