# Issue #540: [cli·低] 域授权旗标裸值绑定吞掉脚本路径：无入口程序落入 code-string 通道，诊断错位

- 类别：CLI
- 风险：低（`--allow-net <script>` 这一自然拼法丢失脚本；错误信息与真实原因无关）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收。空格形态的取值契约以 SPEC §20.11 为准，守卫的裸值断言据此更正；无入口程序时报告 "al: no script given"，不再落入代码字符串通道。修复记录见 reviews/issues/tofix_issue_540.md）

## 现象（实测，macOS arm64 release）

```
al --permission --allow-net script.al
→ [AL1001] <code-string>:1:1: can not handle token: [Separator: ?]   rc=1
```

#401 修复把域授权旗标改为"改绑裸值并归一 --flag="：`--allow-net script.al` 把脚本路径绑为旗标值（设计内），但"无入口程序"状态落进 code-string/REPL 通道，报出与"缺脚本"无关的 token 诊断。`--allow-net= script.al` 与裸脚本运行正常（对照）。

## 复现测试用例

`tests/cli/test_cli_flag_value_script.al`（守卫已写入仓库，当前 RED：断言裸值拼法应运行脚本）。

## SPEC 引用

§16.1（CLI 选项语法：值选项与位置参数的边界；无入口程序的诊断契约）。

## 源码证据

`lang/c/cli/options.cc`（共享边界扫描器的裸值绑定分支）与入口程序缺失检查的顺序。

## 修复方向

值选项绑定位置参数前先核对剩余位置参数是否构成入口脚本（存在入口则旗标走无值/`=` 语义并报 requires a value）；无入口程序时报告 "no script given" 而非进入 code-string 通道。

## 2026-12-20 开发方分析（守卫前提与既有已验收守卫直接冲突，待审计方裁定，未动码）

#540 守卫（`tests/cli/test_cli_flag_value_script.al`）与既有已验收守卫
`tests/cli/test_allow_flag_value_optional.al`（#328 修复批次的验收资产）对**同一形状**
断言相反：

- #540 守卫：`--allow-net app.al`（裸值 + 已存在脚本）**必须运行脚本**
  （`out2.contains("script-ran")`）。
- #328 守卫：`--allow-fs-read child.al`（裸值 + 已存在脚本）**必须不运行脚本**
  （`!out2.contains("grant-all-ok")`，"The value is mandatory: the space form takes
  the script path as its value"），且其头注明言 "Both --help and SPEC now state this
  contract"——#328 修复批次的 SPEC/帮助文本同步钉的就是"空格形态取值"契约。

两种契约不可并存：入口脚本优先（#540 意图）与取值强制（#328 钉定）必须二选一。
开发方实现了入口脚本优先面并实测：#540 守卫转绿、#328 守卫转红——按"守卫资产
不改、冲突待裁定"纪律回退实现，SPEC §18.1 的同款补条一并撤回。

裁定要点（待审计方）：其一，两份守卫何者代表现行契约；其二，若采入口脚本优先，
#328 守卫与对应 SPEC/帮助文本需同步修订；其三，裁定后开发方按结论实现并让胜出
守卫转绿。#401/#328 的修复记录与 #540 的"设计内"表述同列对照。
