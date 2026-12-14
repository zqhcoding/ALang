# tofix_issue_110: 存在停车协程时主协程 exit(0) 以致命 SystemExit 渲染

- **根因**: 与 #108 同一根因。exit(0) 抛出的 SystemExit 自 main 切片向外展开时，若 main
  切片运行期间的环境观察驱动标记已被此前某次"观察驱动故障重抛"泄漏为非 main 帧地址
  （Slab 地址复用后别名命中），RunCoroSlice 末尾的故障分类会把结果判入泵包含分支：
  SystemExit 被当作普通协程故障记录在 mainCoro 上，并计入无人观察记账；legacy 路径在
  mainCoro 完成后无人重抛，Run() 正常返回，退出期 deferred fatal 就以
  `SystemExit: SystemExit`（exit(0) 处位置）渲染并 exit(1)。Windows 上的复现链条是：
  https 测试自建 TLS 握手失败，进入 SKIP 分支 exit(0) 时服务器协程仍处于停车，
  且此前调度路径遗留了泄漏标记。
- **修复**: 不需要独立的实现改动。tofix_issue_108 的 `SliceFaultClassifyGuard`（异常安全标记恢复）
  消除了泄漏源，main 切片运行期间 `observerDriveTarget_ == mainCoro_` 始终成立，
  SystemExit 走正确的重抛路径，`VM::Run` 的 SystemExit 分支按 `.code` 退出。
- **验证**（Windows 实机，<checkout>，MSVC，AL_CO_MAXPROCS=1）:
  - 修复前：`tests/http/test_http_post_streaming_https.al` SKIP 分支渲染 `SystemExit: SystemExit` + rc=1
    （issue 单原始复现）。
  - 修复后：同一测试输出 `SKIP (network unavailable: OSError): test_http_post_streaming_https`，rc=0，
    重复运行稳定；不再有任何致命渲染。
  - 定向对照（macOS，用能复现泄漏形状的构造 probe：coro-obs 观察故障 + 停车协程 + 主协程 exit(0)，
    单 worker+stress）：修复前 rc=0（该泄漏地址未别名命中 main，属侥幸）；修复后语义由 guard
    结构性保证，rc=0 稳定。
  - 回归范围同 tofix_issue_108（全量套件 0 失败）。
- **状态**: resolved（2026-09-30 审计方验收通过；#108 同根因一并完成）

## 审计方验收（2026-09-29/30，macOS + Windows 实机）

- 存在停车协程、主协程 `exit(0)` 时：rc=0 干净退出，default/单worker/stress/单worker+stress 四种模式全部通过。
- Windows 实机 https SKIP exit(0) rc=0，重复运行稳定（2026-09-29）。与 #108 同根因，一并完成。
- 状态：resolved
