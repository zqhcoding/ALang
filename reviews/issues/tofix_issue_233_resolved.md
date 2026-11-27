# tofix_issue_233: deep_return_forest RSS 棘轮：candidate-pin claim 竞态（归档补建）

- **状态**: resolved（2026-11-07 审计方验收通过。本档案由审计方审计于 2026-11-07 补建：原批次只在台账的状态列记录，未创建 tofix 文件）
- **登记日期**: 2026-10-30
- **关联**: 见 summary.md 对应行与 issue 单原文

## 修复

- `2a414461`：candidate-pin floor（下限值）的 claim 改为先清标志位、再执行 CAS。并发递减窗口内的重复入队（双条目、双计数）是 RSS 棘轮的主要特征

## 验收

mem_suite deep_return_forest 锯齿平稳 PASS（2026-11-07 审计方复跑 29/29）
