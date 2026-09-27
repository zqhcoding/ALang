# tofix_issue_75 — typed catch 容器/类实例过滤器失效

- **来源**: issue_75_typed_catch_container_filter_miss_20260923.md
- **根因**: InstTypeCheck 非 SlotException 分支用 GetSlotTypeStr（SlotObject 一律 object），与 type().name 解析链分叉
- **修复**: ObjectTypeMatchesCatchFilter 镜像 type() 链 + 基类链（642a0ded）
- **验证**: tests/exception/test_typed_catch_container.al 转正（list/dict/set/类实例 4 场景）
- **验收**: 2026-09-27 蓝军验收通过（2026-09-27 按 §3.2.1 重命名 tofix_issue_75_resolved.md 闭环）。
