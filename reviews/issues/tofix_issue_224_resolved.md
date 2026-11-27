# tofix_issue_224: spawn 管道 writeBytes(bytes) 重载与 NUL 载荷契约（归档补建）

- 状态: resolved。2026-11-07 审计方验收通过。本档案由审计方在 2026-11-07 审计时补建：原批次只在登记表格的状态列里记录，没有写入 tofix 文件。
- 登记日期: 2026-10-26
- 关联: 见 summary.md 对应行与 issue 单原文

## 修复

- `9f227e7d`/`66a2261b`/`cc64a0d0` 专项审计之后开发方定案：writeBytes(bytes) 重载在两侧都实现完成、resultStrLen 从 int 改为 size_t、NUL 文本契约改为用 write(text) 显式表达

## 验收

os/functions 聚焦套件 76/76，连续 3 轮全绿（2026-11-07 审计方复跑）。审计方专项审计（2026-10-29）通过。
