# Issue #327: [cli·中] AL_OPTIONS 拒绝自家白名单宣称接受的控制选项（--max-* / --capability-scan）→ 宿主级自断

- **分类**: CLI 选项通道 / `AL_OPTIONS` 预设（`lang/cli/options.cc`）
- **风险**: 中。环境变量里设置一个「白名单里、错误文案里都宣传可用」的
  选项，会使每一次解释器调用在未运行脚本前 exit(1)；宿主按文档注入预算选项时，
  整体调用自行中断。
- **日期**: 2026-11-25（审计方审计 5c2c95a7b）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_327_resolved.md`）。原状态记录：tofix（2026-11-27，待审计方验收）

## 现象（实测）

```bash
AL_OPTIONS=--max-heap=100000000 output/bin/al script.al
# Picked up AL_OPTIONS=--max-heap=100000000
# AL_OPTIONS only accepts control options; got '--max-heap=100000000'   → rc=1
```

`--max-heap/--max-output-bytes/--max-fs-bytes/--max-coroutines/--capability-scan`
同在 `kControlOptionNames`（options.cc:93-105）与错误文案的接受清单
（options.cc:344-346 "--max-* … --capability-scan"）中，但
`ApplyCapabilityFlag`（options.cc:168-302）无对应分支 → 白名单通过后落空
→ 报"only accepts control options"+exit(1)。

## 复现测试用例

- `tests/cli/test_al_options_budget_flags.al`：守卫（固定「白名单=可应用集」
  契约：AL_OPTIONS=--max-heap 下脚本仍运行 rc=0），当前预期失败（红）。
- 现有 `test_al_options_env.al` 五臂未覆盖 `--max-*`/`--capability-scan` 拾取
  （覆盖缺口一并记录）。

## 源码证据与修复方向

- 判定链：`IsControlOptionName`（options.cc:107-…）⇒ true，
  `ApplyCapabilityFlag` ⇒ false ⇒ `:349-352` 报错 exit(1)。
- 修复二选一（Owner 定论）：
  (a) 通道改为实际应用预算/扫描选项（与 CLI 形态对齐）。推荐此项，白名单本身体现了该意图；
  (b) 从 `kControlOptionNames` 与错误文案移除五名（同步 `--help`），
      报错信息改为逐名指认。
- 无论取向：白名单、应用函数、错误文案三者必须一致；守卫补 `--max-output-bytes`
  与 `--capability-scan` 臂由开发方定论后随修复扩展。

**验收标准**：红守卫转绿；`test_al_options_env.al` 增臂覆盖被选方向。
