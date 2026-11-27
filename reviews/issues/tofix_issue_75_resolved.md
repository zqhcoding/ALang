# tofix_issue_75: typed catch 对容器与类实例的类型过滤器失效

- **来源**: issue_75_typed_catch_container_filter_miss_20260923.md
- **根因**: InstTypeCheck 的非 SlotException 分支使用 GetSlotTypeStr，SlotObject 一律报 object，与 type().name 的解析链不一致，两条路径分叉
- **修复**: 新增 ObjectTypeMatchesCatchFilter，镜像 type() 解析链并沿基类链匹配（642a0ded）
- **验证**: tests/exception/test_typed_catch_container.al 转为正式用例（覆盖 list/dict/set/类实例 4 个场景）
- **验收**: 2026-09-27 审计方验收通过；2026-09-27 按 §3.2.1 重命名为 tofix_issue_75_resolved.md，本单工作至此完成。
