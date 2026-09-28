# tofix_issue_99 — coroutines() 合并停车注册表，WAITING 协程可观测

- **采纳**: 提案 1（实现增强）——泄漏协程只在 WAITING 态显形，"仅就绪队列"语义使内省对该类问题零可观测
- **修复**: coroutines() 快照合并 nativeParkedCoros_（channel/mutex/wg/select/sleep/原生 I/O 全部 CoroBlock 停车均登记于此）+ 从已收集帧的 resultWaiters 传递性收割结果等待者（并行侧持 sched_->mu）；去重并排除主协程/DONE/生成器帧
- **SPEC**: §13.13.4 明文包含停车中协程与"正在执行中的协程可能短暂不在快照内"
- **验证**: tests/coroutine/test_coroutines_waiting_visibility.al（sleep/channel/result 三类停车可见 + 排空 + 双模式）
- **验收**: 待蓝军回归
