# tofix_issue_89 — 原生模块错误通道 status 形态 + ABI 稳定窗口（三阶段全部闭环）

- **来源**: issue_89_design_native_error_channel_exceptions_20260923.md
- **阶段 1（短期·已实施 2026-09-27）**: SPEC §21.1 模块工具链一致性约束文档化（eb6d7b6f、4c60939e）
- **背景**: 三阶段修订提案（2026-09-23 立案）。本单关闭中/长期两项。
- **中期实施（status 形态错误通道）**: `LangModuleApi` 尾部追加 `SetPendingError(api, typeName, msg)`
  ——原生函数以「存储 + 正常返回」报告失败（返回值被丢弃），VM 在调用边界（CallNative 与
  InstCallMethod 两条原生派发路径）消费槽位并在**自身栈帧内**抛出等价类型化异常——无 C++ 异常
  跨越 dlopen 边界，纯 C / 异常 ABI 不同的模块可报错。契约：pending 槽按调用为周期（每次原生调用
  入口清除，线程 api 克隆复用防陈旧泄漏）；与 CoroBlock 不可并用（已停车调用丢弃槽位，重派发重报）。
  throw 形态保留为 C++ 便利层，两种通道并存（§3.2.1 提案的「注册时声明」简化为「按函数内调用形态
  自然并存」——同一模块可混用两种通道，无需注册期声明）。
- **长期实施（ABI 稳定窗口）**: SPEC §21.1 增补成文规则——结构体只允许尾部追加；既有成员偏移/
  签名一经发布即冻结；不兼容变更（改签名/删成员/调顺序/LangSlot 布局）必须递增
  `LANG_MODULE_API_VERSION`，VM 按版本校验拒绝失配模块；尾部追加不递增（旧模块只读已知前缀）。
- **验证**: 探针 fixture 增补 `statusPlain`（nullptr 类型 → 普通 RuntimeError 形态）/`statusTyped`
  （ProbeStatusError 类型化 catch 匹配）/`statusClean`（跨调用无陈旧 pending 泄漏）；
  守卫 `tests/native_module/test_api_probe_status_error.al`（五断言：类型化/普通/返回值丢弃/无泄漏/
  可捕获后继续）；native_module 类别全绿；SPEC §21.1（status 通道 + ABI 稳定窗口规则）与 §21.10
  （SetPendingError 用法与 ALang 侧行为）同步。
- **状态**: resolved（三阶段全部闭环；status 形态为既有 throw 通道的并存扩展，不改变默认通道）
