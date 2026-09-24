# tofix Issue #89: [设计评审] 原生模块错误通道为跨 dlopen 边界的 C++ 异常

- **修复**: 2026-09-24
- **对应 issue**: `issue_89_design_native_error_channel_exceptions_20260923.md`
- **状态**: tofix（短期项已落实；中/长期为架构演进项，见下）

## 定案与已落实内容

按 issue 的**阶段化提案**，本批落实第 1 步（短期：文档化约束）：

**SPEC §21.1** 新增「工具链一致性要求」注记，明文：

1. 错误通道为跨 dlopen 边界的 C++ 异常（§21.10 ThrowError/
   ThrowTypedError），unwinding 要求模块与 VM 使用**兼容的 C++ 工具链
   与标准库 ABI**（同编译器家族及主版本：clang↔clang、MSVC↔MSVC、
   同版本 libstdc++）；
2. clang 模块载入 MSVC VM、跨 libstdc++ 版本混载等组合属未定义行为面；
3. 返回码 + pending-error 的 status 形态标注为**后续演进方向**
   （中期 `CallProtected`/`mayThrow` 注册标记 + `LastError` 读取；
   长期稳定 ABI 窗口与 §5.3-3 布局冻结线合并定案）——当前异常通道为
   唯一通道，模块发布应随附构建工具链说明。

不改变任何运行时行为；现有模块无需重编。

## 中/长期演进（记录，未实施）

- **中期**：LangModuleApi 增补 status 形态注册标记（`mayThrow=false`
  → VM 侧 try/catch 包装转 pending-error，`api->LastError` 读取），
  异常形态保留为 C++ 便利层，两种并存由注册时声明。涉及 LangModuleApi
  布局尾部追加 + 版本握手语义，需独立单评审。
- **长期**：稳定 ABI 窗口（布局冻结线 + version 递增规则成文），
  与 7A 设计评审 §5.3-3 合并定案。

## 验证记录（红方）

- SPEC §21.1 文档核验（内容对照 7A 报告 §5.3-1 与本单提案一致）；
  无代码行为改动，原生模块套件回归随全量验证执行。
