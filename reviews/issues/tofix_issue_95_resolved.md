# tofix_issue_95: 单 worker 与并行运行时故障语义分歧（§13.14）

- **定论**: 并行形态为权威（即 issue 的修复方向）。观察者捕获形态 = RuntimeError + "unhandled exception in coroutine: <file>:<line>: <原始消息>"；27.5.1 的"类名保留"解释为顶层报告渲染保留原始形态（Run() 已实现的前缀剥离 + 类名还原）
- **修复**: RunCoroSlice 的 rethrow 不再对普通协程携带原始 SlotException 值槽（生成器保留，13.9.1 要求 next() 抛原始异常，ThrowGeneratorFault 按同形态重建）；单 worker 的 waitAny 故障拦截随 #96 包含化消除（泵驱动切片故障记入句柄 → DONE 扫描返回索引）；无人观察的故障在两种运行时下统一为退出期 deferred fatal
- **验证**: tests/coroutine/test_fault_class_dualmode.al（coro-obs/waitAll/waitAny/main-obs 四形态 + 排空，双运行时逐字一致）
- **验收**: 待审计方回归
