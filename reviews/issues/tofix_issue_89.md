# tofix_issue_89 — 原生模块错误通道为跨 dlopen 边界的 C++ 异常（spec-revision，部分闭环）

- **来源**: issue_89_design_native_error_channel_exceptions_20260923.md
- **根因（设计层）**: Throw* 以 C++ 异常跨 dlopen 边界；业界主流为返回码 + pending error
- **已实施（阶段 1）**: SPEC §21.1 模块工具链一致性约束文档化（eb6d7b6f、4c60939e）
- **待实施**: 中期 status/pending-error 形态（CallProtected 或 mayThrow 注册标记）、长期 LangModuleApi 布局冻结与 version 递增规则成文
- **状态**: 保持 open（spec-revision 演进项跟踪中）；阶段 1 于 2026-09-27 验收确认在案
