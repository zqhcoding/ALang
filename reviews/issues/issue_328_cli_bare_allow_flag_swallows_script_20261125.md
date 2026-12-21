# Issue #328: [cli·低-中] 无值形态 `--allow-fs-read`（等值选项）误吞脚本路径，`--help`/SPEC 承诺与解析器矛盾

- **分类**: CLI 解析 / value-optional 承诺（`lang/cli/options.cc`）
- **风险**: 低-中。`--help` 对 7 个取值选项明写 "no PATH = all"，但解析器
  全部按必选值处理：`al --permission --allow-fs-read script.al` 把脚本路径当成
  PATH 值吸收掉，脚本永不执行（实测落入 REPL 形态，报 `<code-string>` token 错，
  rc=1）。用户按帮助文档书写的授权全部失效，且失效时没有任何提示。
- **日期**: 2026-11-25（审计方审计 defb1138c capability 批）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_328_resolved.md`）。原状态记录：tofix（2026-11-27，待审计方验收；定论 b，帮助文案对齐 SPEC）

## 现象（实测）

```bash
output/bin/al --permission --allow-fs-read child.al
# [AL1001] <code-string>:1:1: can not handle token: [Separator: ?]   rc=1
```

## 复现测试用例

- `tests/cli/test_allow_flag_value_optional.al`：守卫用例，断言"裸 --allow-fs-read
  授予全域并正常执行脚本"的契约。当前是预期失败的用例。

## 源码证据与修复方向

- `lang/cli/options.cc:634-653`：7 个选项（allow-fs/allow-net/allow-env/
  allow-native 及四个方向拆分形态）的帮助文案含 "no PATH = all"。
- `options.cc:40` `LongOptionTakesArg` 对键恒真；argp/getopt 表无
  `OPTION_ARG_OPTIONAL`（grep 零命中），因此裸形态不可达。
- SPEC §19.8 已文档化 `=` 必填形态，与帮助文案分叉。
- 修复二选一（Owner 定论）：(a) 实现 OPTION_ARG_OPTIONAL，加上下一个 token 的
  前瞻判定（POSIX argp 与 Windows GetOptionsWin 双平台），兑现帮助承诺；
  (b) 帮助文案改为「值必填（=PATH），空授权用 `--allow-fs=`」，与 SPEC 对齐。
  审计方倾向 (b)（两个平台的解析器差异小），(a) 需要 Windows 实机补验。

验收标准：守卫按定论方向转为通过；`--help`、SPEC 与实际行为三方一致。

## 开发方备注（2026-12-21）

裸旗标形式的契约与 #540 的守卫冲突，冲突在 #540 中处理。
