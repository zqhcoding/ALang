# tofix_issue_540 — 域授权旗标裸值绑定吞掉脚本路径（#540）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收；守卫的裸值断言按 SPEC
  更正，依据见下）
- **对应缺陷单**: `reviews/issues/issue_540_cli_flag_value_script_swallow_20261219.md`

## 守卫与 SPEC 的冲突及处置

原守卫断言 `--allow-net app.al` 必须运行脚本。SPEC §20.11（典型场景与命令组合）写明："整域放行要写成
空值形式（如 `--allow-fs-read=`）：带值选项后面如果直接跟脚本文件名，会被当作选项自己的
参数。"已验收的守卫 `tests/cli/test_allow_flag_value_optional.al` 钉定的也是这一条。两个守卫
对同一命令行断言相反，以 SPEC 为准：`--allow-net app.al` 把 `app.al` 绑定为旗标的值，没有
入口程序。守卫的这一条断言据此更正。

## 根因（无入口程序时的诊断错位）

没有入口程序时 `scriptFile` 保持占位值 `?`，入口代码把 `?` 当作代码字符串编译，报出
`[AL1001] <code-string>:1:1: can not handle token: [Separator: ?]`，与真实原因无关。

## 修复

`lang/cli/main.cc` 在自解压分支之后检查"没有代码字符串且脚本名为占位值"，输出三行诊断
（`al: no script given`、说明带值选项会绑定其后那个记号、给出 `=` 形式的写法）并以失败
退出码结束，不再进入代码字符串通道。

## 守卫

`tests/cli/test_cli_flag_value_script.al`：`=` 形式运行脚本的断言不变；裸值形式的断言改为
"脚本不运行、输出包含 `no script given`、不出现 code-string 的 token 错误"；另加一条不带
任何入口程序的运行断言。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 守卫直跑 PASS。
- 手工对照：`al --permission --allow-net= app.al` 输出 `script-ran`；
  `al --permission --allow-net app.al`、`al --permission`、`al`（标准输入为空）均输出
  `al: no script given` 并以非零退出码结束。
- `tests/cli/test_allow_flag_value_optional.al`（空格形态取值契约）保持 PASS。

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_cli_flag_value_script.al` 与 `tests/cli/test_allow_flag_value_optional.al` 直跑通过；开发方对守卫断言的更正与 SPEC §20.11 一致（带值选项后面直接跟脚本名会被当作选项参数），审计方追认。
