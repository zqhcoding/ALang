# tofix_issue_481 — http 请求上下文释放路径的防御式收口（#481）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方加固完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_481_http_context_free_abort_20261213.md`

## 根因方向

单次观测的 "pointer being freed was not allocated" 中止。逐项审计排除了单内原有前提
（上下文自引入即 calloc 分配；响应 body、header 双数组、errHost 均从 worker 结果窃取并在
结果侧同步置空；header 双数组由同一循环填充并以实际填充数回写 `numHeaders`），未发现单
调用路径上的坏指针来源。遗留的两个机制面按防御式修复收口：等待旗标无同步并发读写，
以及释放函数可重入（字段释放后不清空，任何重复或竞争的释放调用都会精确复现该中止）。

## 修复内容

1. 等待旗标 `resolved`/`cancelled`/`deferredFree` 由普通 int 改为 `std::atomic<int>`
   （事件循环、worker 完成回调与放弃方线程三方读写；`HttpHvDoAsync` 的 null-URL 分支
   在调用线程上直接执行完成回调，与事件循环定时器回调并发）。
2. `HttpContextFree` 加 `freed` CAS 一次性守卫（后到方直接返回），各字段释放后置空；
   入口日志带 `resolved/cancelled/deferred/errcode` 诊断态，被吸收的重复释放打
   `suppressed` 警告行。

## 守卫

浸泡探针 `tests/handover/http_free_soak/soak.al`（README 附环境变量与观察项；交接件，
不进默认套件）。

## 验证记录（2026-12-22 起，macOS arm64）

- 本机 200 对连接失败调用全绿。
- 加固后本机全量 http+socket 类目与 gc 类目回归通过。
- Linux 主机（x86_64，变基前的树 `95bc423c2`，所含的本修复与变基后的树 `da2872313` 相同）：
  `soak.al` 默认 2000 对调用全绿（refused=4000 other=0，退出码 0），2026-12-23。
- Windows 主机（x86_64，树 6910bf7d1）：`soak.al` 默认 2000 对调用全绿（refused=4000
  other=0，退出码 0，PASS 行输出于日志尾部），2026-12-26。注：该主机防火墙对 port 1
  丢弃而非拒绝，每对调用吃满 1s connectTimeout，全程约 70 分钟； refused 计数精确
  4000 说明每次调用都以类型化连接错误收尾，与 Linux/macOS 画像一致。
- 复现窗口若再次出现：优先取 `AL_HTTP_LOG=0` 下含 `suppressed` 或中止点前后的
  `[HttpContext]` 日志窗口。

## 审计方验收记录（2026-12-30）

`tests/handover/http_free_soak/soak.al` 以 `SOAK_HTTP_ITERS=300` 运行：`PASS: http free soak, 300 call pairs, refused=600 other=0`，退出码 0；等待旗标改为原子量与释放 CAS 守卫的修复读码成立。
