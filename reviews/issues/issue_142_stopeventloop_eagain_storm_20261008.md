# 142 — [VM/事件循环] StopEventLoop write(stopPipe) EAGAIN 风暴:停机阶段多线程紧循环写满管道且无退避

- **分类**: VM 运行时(事件循环停机路径 × 日志噪声 × 关停延迟)
- **风险**: **低**(非内存安全;停机阶段 CPU 空转 + 每次数万行 ERROR 日志;进程最终正常退出)
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过：修复代码审读（stopped.exchange 幂等）+ 全量套件停机路径绿）

## 现象(实测,macOS arm64 ASan 构建)

跑 `tests/gc/mem_suite/src/mem_exception_churn.al`(ASan 慢化时序)后,进程关停阶段 stderr 被
`StopEventLoop` 错误刷屏约 2.27MB/4 轮(≈ 每轮 5-6 万行),多线程并发出现
(main、worker 线程、协程上下文标记 C13 等):

```
2026-10-07 21:27:27.236 P95256 Tf1548f8f ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
2026-10-07 21:27:27.242 P95256 Tf1548f8f ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
...(持续 ~150ms 数千行/秒)...
2026-10-07 21:27:27.279 P95256 T5ccdee6d C13 ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
```

errno=35 = EAGAIN(资源暂不可用):macOS 实现用 1 字节写 `stopPipe[1]` 唤醒事件循环
(event_loop.cc `StopEventLoop`),管道缓冲 64KB = 65536 个待消费的停机字节。填满后每个后续
`StopEventLoop` 调用都 EAGAIN 并打一条 ERROR——即**有调用方在紧循环中反复调用 StopEventLoop**
(疑似每个退出中的协程/worker 各自调用,而非单次),且 `stopped` 标志置位后无人再消费管道。

## 影响

- 关停阶段多线程空转重试(CPU)与管道写系统调用风暴;
- 日志文件被无效 ERROR 淹没,掩盖真实诊断信号;
- Linux(eventfd)与 Windows(WakeupEventLoop)路径是否同样存在风暴未逐一验证(eventfd 8 字节定长写
  EAGAIN 概率低,Windows 形态不同),修复时应一并核对。

## 根因方向

1. `StopEventLoop` 无幂等/去重:已 `stopped` 仍重复写;
2. 某个退出路径在紧循环中调用 StopEventLoop(调用方清单:`VM` 关停、`RunExitHandlers`、模块
   adapter——socket_adapter.cc 有 10+ 调用点);
3. EAGAIN 仅 LOG_E 无退避/去重,放大为风暴。

## 复现

```bash
# macOS ASan 构建:
ASAN_OPTIONS=quarantine_size_mb=32 output/bin/al tests/gc/mem_suite/src/mem_exception_churn.al 2>err.txt
# 观察 err.txt 尾部 [ERROR] StopEventLoop 行数量(≥数万行)
```

## 修复方向(未实施)

- `StopEventLoop` 以 `stopped.exchange(true)` 幂等化:首次调用才写管道;
- EAGAIN 分支静默(stopped 已置位时该写失去意义)或限频;
- 排查重复调用方是否语义上应共享单次停机广播。
