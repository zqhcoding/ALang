# 142 — [VM/事件循环] StopEventLoop write(stopPipe) EAGAIN 风暴:停机阶段多线程紧循环写满管道且无退避

- **分类**: VM 运行时(事件循环停机路径、日志噪声、关停延迟)
- **风险**: 低(不是内存安全问题;停机阶段 CPU 空转,并且每轮产生数万行 ERROR 日志;进程最终正常退出)
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过：修复代码审读（stopped.exchange 幂等）+ 全量套件停机路径绿）

## 现象(实测,macOS arm64 ASan 构建)

运行 `tests/gc/mem_suite/src/mem_exception_churn.al`(ASan 把时序放慢)之后,进程关停阶段的
stderr 被 `StopEventLoop` 的错误输出淹没,4 轮累计约 2.27MB,≈ 每轮 5-6 万行。
多个线程并发出现该输出(main、worker 线程、协程上下文标记 C13 等):

```
2026-10-07 21:27:27.236 P95256 Tf1548f8f ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
2026-10-07 21:27:27.242 P95256 Tf1548f8f ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
...(持续 ~150ms 数千行/秒)...
2026-10-07 21:27:27.279 P95256 T5ccdee6d C13 ERROR [event_loop.cc:1311 StopEventLoop] StopEventLoop: write(stopPipe) error (errno=35)
```

errno=35 = EAGAIN(资源暂不可用):macOS 实现用 1 字节写 `stopPipe[1]` 唤醒事件循环
(event_loop.cc `StopEventLoop`),管道缓冲 64KB = 65536 个待消费的停机字节。填满后每个后续
`StopEventLoop` 调用都返回 EAGAIN 并打一条 ERROR。这说明有调用方在紧循环中反复调用
StopEventLoop(疑似每个退出中的协程或 worker 各自调用一次,而不是只调一次),并且
`stopped` 标志置位之后没有人再消费管道。

## 影响

- 关停阶段多线程空转重试，消耗 CPU，并产生大量管道写系统调用;
- 日志文件被无效 ERROR 淹没,掩盖真实诊断信号;
- Linux(eventfd)与 Windows(WakeupEventLoop)两条路径是否也会出现同样的大量重复日志，
  尚未逐一验证(eventfd 是 8 字节定长写，出现 EAGAIN 的概率低，Windows 的形态不同)。
  修复时应一并核对。

## 根因方向

1. `StopEventLoop` 没有幂等也没有去重:`stopped` 已经置位时仍然重复写管道;
2. 某个退出路径在紧循环中调用 StopEventLoop。调用方清单:`VM` 关停、`RunExitHandlers`、模块
   adapter，其中 socket_adapter.cc 有 10+ 调用点;
3. EAGAIN 分支只记 LOG_E，既没有退避也没有去重，因此被放大成大量重复日志。

## 复现

```bash
# macOS ASan 构建:
ASAN_OPTIONS=quarantine_size_mb=32 output/bin/al tests/gc/mem_suite/src/mem_exception_churn.al 2>err.txt
# 观察 err.txt 尾部 [ERROR] StopEventLoop 行数量(≥数万行)
```

## 修复方向(未实施)

- `StopEventLoop` 以 `stopped.exchange(true)` 幂等化:首次调用才写管道;
- EAGAIN 分支不再输出日志(stopped 已置位时这次写已经没有意义)，或者限制输出频率;
- 检查这些重复调用方，确认它们在语义上是否应当共享一次停机广播。
