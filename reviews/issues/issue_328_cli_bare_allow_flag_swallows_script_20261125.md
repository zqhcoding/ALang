# Issue #328 — [cli·低-中] 无值形态 `--allow-fs-read`（等值选项）吞掉脚本路径——`--help`/SPEC 承诺与解析器矛盾

- **分类**: CLI 解析 / value-optional 承诺（`lang/cli/options.cc`）
- **风险**: **低-中** —— `--help` 对 7 个取值选项明写 "no PATH = all"，但解析器
  全部按必选值处理：`al --permission --allow-fs-read script.al` 把脚本路径当
  PATH 值吞掉，脚本**永不执行**（实测落入 REPL 形态报 `<code-string>` token 错，
  rc=1）。用户按帮助文档书写的授权全数失效，且失效形态无声偏航。
- **日期**: 2026-11-25（蓝军审计 defb1138c capability 批）
- **状态**: **open**

## 现象（实测）

```bash
output/bin/al --permission --allow-fs-read child.al
# [AL1001] <code-string>:1:1: can not handle token: [Separator: ?]   rc=1
```

## 复现测试用例

- `tests/cli/test_allow_flag_value_optional.al` —— 守卫（钉「裸 --allow-fs-read
  授予全域并正常执行脚本」契约），当前**预期失败（红）**。

## 源码证据与修复方向

- `lang/cli/options.cc:634-653`：7 个选项（allow-fs/allow-net/allow-env/
  allow-native 及四个方向拆分形）帮助文案含 "no PATH = all"。
- `options.cc:40` `LongOptionTakesArg` 对键恒真；argp/getopt 表无
  `OPTION_ARG_OPTIONAL`（grep 零命中）→ 裸形态不可达。
- SPEC §19.8 已文档化 `=` 必填形态，与帮助文案分叉。
- 修复二选一（Owner 定案）：(a) 实现 OPTION_ARG_OPTIONAL + 前瞻下一 token
  判定（POSIX argp/Windows GetOptionsWin 双形态），达成帮助承诺；(b) 帮助
  文案改为「值必填（=PATH），空授权用 `--allow-fs=`」，与 SPEC 对齐。
  蓝军倾向 (b)（双平台解析器差异面小），(a) 需 Windows 实机补验。

**验收标准**：守卫按定案方向转绿；`--help`/SPEC 与行为三方一致。
