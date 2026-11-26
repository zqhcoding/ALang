# Issue #89 — [设计评审] 原生模块错误通道为跨 dlopen 边界的 C++ 异常，背离业界返回码惯例

- **分类**: 设计评审（LangModuleApi），规格修订提案，来自 7A 设计评审的遗留项
- **风险**: 低-中（限制可移植性与互操作性的上限）
- **日期**: 2026-09-23
- **状态**: resolved（2026-10-01 三个阶段全部完成，见 `tofix_issue_89_resolved.md`：阶段 1 文档化；中期实施了 status 形态的 SetPendingError；长期的 ABI 稳定窗口已成文。throw 通道保留为 C++ 便利层，两种通道并存）

## 复现测试用例

- 现状行为由 `tests/native_module/test_api_probe_throw_attrs.al`（G，同工具链形态）覆盖。本单是设计层修订提案，不是行为缺陷。

## 现象

ThrowError/ThrowTypedError/ThrowTypedErrorEx 以 C++ 异常跨越 dlopen 模块边界。业界全部主流原生 API 采用返回码 + pending-error 模型：

| 实现 | 错误通道 |
|---|---|
| CPython C-API | 返回 NULL + PyErr_Set* |
| Lua C API | 返回码 / lua_pcall 错误值 |
| Node N-API | napi_status + pending exception |
| Erlang NIF | 返回 term / enif_raise_exception |
| JNI | 返回值 + ExceptionCheck |
| ALang | C++ throw 直接跨越边界 |

## 危害与约束

1. 要求模块与 VM 使用同一 C++ 工具链和异常 ABI（clang 与 MSVC 混用、不同 libstdc++ 混用都是未定义行为）；
2. 跨边界 unwinding 表在部分平台/构建组合缺失；
3. 排除纯 C 编写的模块（lang_module.h 虽是 C 形态，throw 语义要求 C++）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §21.10（ThrowError/ThrowTypedError 「以 C++ 异常长跳」语义）、§21.6 规则 7（异常豁口）。

## 修订提案（阶段化，无兼容包袱）

1. 短期：在 SPEC §21.1 明文「模块必须与 VM 同编译器/标准库构建」，并在 CI 留下双工具链验证记录；
2. 中期：LangModuleApi 增补 status 形态，即 `LangSlot (*CallProtected)`，或者注册时带 `mayThrow=false` 标记，由 VM 侧 try/catch 包装把异常转成 pending-error，调用方经 `api->LastError` 读取。现有 throw 形态保留为 C++ 便利层，两种通道并存，由注册时声明用哪一种；
3. 长期：定义稳定 ABI 窗口（布局冻结与 version 递增规则成文，与 7A §5.3-3 合并定案）。
