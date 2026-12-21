# Issue #326: [cli/security·高] `--permission --no-eval` 组合静默解除整个能力门控（fail-open）

- **分类**: CLI 能力门控 / flags 组合语义（`lang/cli/main.cc`、`lang/c/vm/capability.cc`）
- **风险**: **高**。与已有结论的"标志错位 fail-open"同危害：宿主叠加
  `--no-eval`（形似更严格）后，`--permission` 的全部默认拒绝项（fs/net/env/spawn/
  native…）整体翻为放行。实测 `--permission --no-eval` 下被门控的 `fs.readFile`
  直接成功（rc=0），单用 `--permission` 时正确拒绝（CapabilityError rc=1）。
- **日期**: 2026-11-25（审计方审计 defb1138c 的能力攻击面矩阵）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_326_resolved.md`）。原状态记录：**tofix（2026-11-27，待审计方验收）**

## 现象（实测）

```bash
output/bin/al --permission child.al        # CapabilityError 'fs.read' denied, rc=1
output/bin/al --permission --no-eval child.al  # 打印文件内容, rc=0  ← fail-open
output/bin/al --no-eval child.al           # 放行（solo 形态, 文档语义如此）
```

## 复现测试用例

- `tests/cli/test_permission_no_eval_composition.al` —— 守卫用例，固定双向契约：
  「叠加 deny 不减少 denial」「--no-eval 单独使用时资源门保持开放」。当前
  **预期失败（红）**，组合分支报 "--permission --no-eval ran the gated read (fail-open composition)"。

## 源码证据与根因方向

- `lang/cli/main.cc:254`：`policy.doorsOpen = args.noEval`。注释写明意图是"solo 形态
  只门控 eval"，但代码没有与 `args.permission` 做区分。
- `lang/c/vm/capability.cc:142,169,196,429`：`!enabled || allowAll || doorsOpen`
  一律提前 ALLOW；`:379` 的 `doorsOpen && kind != Eval` 直接放行全部 toggle。
  `--permission` 显式启用的门被第二个标志（--no-eval）整体短路。
- SPEC 与文档没有定义组合语义：`--help` 行「solo gate: resource gates stay open」
  只描述 solo 情形，没有定义与 `--permission` 共存时的优先级。

## 修复方向建议

`doorsOpen` 只在**未显式启用门控**时置位（`args.noEval && !args.permission`），
组合形态即为门控开启且 Eval 继续被拒绝。同时在 `--help`/SPEC §20.4 补一行组合语义。
判定权在 Owner，备选方案是显式拒绝该组合并报错。审计方推荐前者：「叠加 deny 不减少
denial」是能力域既定原则，`--no-*` 全族已按此实现。

**验收标准**：红守卫转绿；能力门控默认拒绝矩阵补上组合分支。
