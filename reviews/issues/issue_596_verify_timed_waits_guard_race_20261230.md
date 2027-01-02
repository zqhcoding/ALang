# issue_596: verify 定时等待守卫在推进虚拟时钟前不等子进程进入下一段等待

- **类别**: 测试守卫（tests/cli/test_cli_verify_timed_waits.al 与 verify_child_timed_waits.al）
- **风险**: 低（守卫在 Linux 构建主机上约每 5 次失败 4 次，在负载较高的机器上偶发；`al verify` 的虚拟时钟与各类等待的
  行为本身正确）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Linux 构建主机的全量套件中发现并修复，待审计方验收）

## 现象

Linux 构建主机全量套件主轮 `tests/cli/test_cli_verify_timed_waits.al` 判负，单独复跑 5 次 4 次判负，失败点有两种：

```
AssertionError: the verification child never logged 'SIGNAL false'; log: WG-TIMEOUT at 300
... PTY-DATA true at 2600
```

```
AssertionError: two identical verification runs diverged
```

失败时子进程停在某一步之后，驱动进程已经推进了时钟，但下一步的等待没有到期。

## 根因

驱动进程在某一步的日志出现后立刻推进虚拟时钟，子进程则是在写出这一步的日志之后才进入下一段等待，而每段等待的
截止时间按进入等待时读到的时钟计算。子进程主线程如果在两条语句之间被抢占或停在安全点上的时间超过驱动进程的
文件轮询间隔，推进就发生在进入等待之前，截止时间落在推进后的时钟上，双方互等到超时。协程内的等待与顶层的
`signal.waitSignal`、`time.sleep` 都是同一形态；顶层的两段等待进入得最晚，最容易命中。

## 修复内容

- 驱动进程在每次推进时钟之前等待 50ms，让子进程先进入下一段等待。
- 子进程在进入顶层 `signal.waitSignal` 与最后一段 `time.sleep` 之前各写一行就绪标记，驱动进程看到标记后才推进。

## 复现测试用例

`tests/cli/test_cli_verify_timed_waits.al`（修复前在 Linux 构建主机上单独复跑 5 次 4 次判负）。

## 验收标准

守卫在三个平台上连续 20 次通过。
