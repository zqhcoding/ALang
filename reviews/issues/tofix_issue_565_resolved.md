# tofix_issue_565 — run.sh 读取 ut_budget.txt（#565）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_565_runsh_ignores_ut_budget_20261224.md`

## 根因

见发现单。每 UT 的预算标记 `ut_budget.txt` 只被 `tests/run.ps1` 读取，`tests/run.sh` 对所有
UT 使用 10 秒默认值；基线 7.4 秒的 safepoint_pool 在套件负载下超过 10 秒即被静默截断判负。

## 修复内容

`tests/run.sh` 在 cli 例外之后读取 `ut_budget.txt` 首行整数（空白与非整数值保持默认），与
`tests/run.ps1` 的既有逻辑一致。

## 守卫

无新增守卫（套件基建行为；Linux 修复后 tip 的全量轮 UT 阶段即守卫）。

## 验证记录（2026-12-24）

- 套件外直跑计时：safepoint_pool 单次 7.3 到 7.4 秒（主机空闲），超过 run.sh 的 10 秒默认
  预算只在有负载时发生；标记值 60 秒与实测相称。
- Linux 修复后 tip（`4c0e6b3ef`）的全量轮：主轮 1771/1771 全绿，safepoint_pool 在标记的
  60 秒预算下通过，七个模式轮全部无失败。

## 审计方验收记录（2026-12-30）

套件基建修正：`tests/run.sh` 与 `tests/run.ps1` 的预算解析读码对称，无需专属守卫。
