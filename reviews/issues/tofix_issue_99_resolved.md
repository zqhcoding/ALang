# tofix_issue_99 — coroutines() 合并挂起注册表，WAITING 态协程可被观测

- **采纳**: 提案 1（实现增强）。泄漏的协程只在 WAITING 态暴露出来；若 coroutines() 采用"仅就绪队列"语义，这类问题在内省结果中完全不可见
- **修复**: coroutines() 快照合并 nativeParkedCoros_（channel/mutex/wg/select/sleep 及原生 I/O 的所有 CoroBlock 挂起都登记于此），并从已收集帧的 resultWaiters 传递性地收集结果等待者（并行侧持有 sched_->mu）。结果去重，并排除主协程、DONE 态和生成器帧
- **SPEC**: §13.13.4 明文规定快照包含挂起中的协程，以及"正在执行中的协程可能短暂不在快照内"
- **验证**: tests/coroutine/test_coroutines_waiting_visibility.al（sleep/channel/result 三类挂起均可见；排空后的行为；双模式）
- **验收**: 待蓝军回归
