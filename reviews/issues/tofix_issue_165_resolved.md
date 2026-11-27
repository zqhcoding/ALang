# tofix_issue_165: wait 链原生栈耗尽

- **修复提交**: e193a186
- **根因**: 嵌套 wait-drive 泵每层约 90KB 原生帧无记账，约 91 层（8MB 栈）概率性静默 SIGBUS/SIGILL
- **修复**: RunCoroUntilDone 免计入口后深度记账（默认 64，AL_CO_WAIT_CHAIN_DEPTH 可调）超限抛可捕获 RuntimeError + 每线程 256KB 备用信号栈 + SA_ONSTACK
- **开发方验证**: 守卫 test_co_wait_chain_native_stack 三模式绿；A/B 对照证据 0 字节→193 行
- **审计方验收（2026-10-10）**: 守卫 ×3 模式 39/39 + 边界探针（单 worker 63/65 精确、env 双模式有效、并行 D5000 触发——记账对象=每线程真嵌套泵深度）
