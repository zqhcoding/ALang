# tofix_issue_224 — spawn 管道 writeBytes(bytes) 重载与 NUL 载荷契约（归档补建）

- **状态**: resolved（2026-11-07 蓝军验收通过；本档案 2026-11-07 蓝军审计补建——原批次以台账状态列承载，未落盘 tofix 文件）
- **登记日期**: 2026-10-26
- **关联**: 见 summary.md 对应行与 issue 单原文

## 修复

- `9f227e7d`/`66a2261b`/`cc64a0d0` 专项审计后红方定案：writeBytes(bytes) 重载双侧落地、resultStrLen int→size_t、NUL 文本契约以 write(text) 显式表达

## 验收

os/functions 聚焦套件 76/76 ×3 全绿（2026-11-07 蓝军复跑）；蓝军专项审计（2026-10-29）通过
