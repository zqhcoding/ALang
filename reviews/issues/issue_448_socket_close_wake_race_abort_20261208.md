# 448 — socket close 与停放唤醒竞态偶发 SIGABRT（co_socket_close_wake_race）

分类为 VM 协程/网络唤醒竞态。风险为高。2026-12-08 登记，状态为 resolved（2026-12-10 验证）。

## 观测行为（实测）

macOS（arm64，Release）直跑 `tests/coroutine/test_co_socket_close_wake_race.al`，约 1/4 概率
SIGABRT 崩溃（四次直跑：1 次崩溃 + 3 次通过），非确定性。崩溃头特征：

```text
[CRASH] why: SIGABRT
[ABORT] exception: none (direct abort/assert)
```

崩溃前无 AL 层输出（VM 内部断言直接中止），crash dump 的事件环末段为连续的 tag=2 唤醒记录
夹一条 tag=3（park）记录。Linux 主机同测试在全量套件的 Single-Worker Round 与
Forced-Parallel Round 两轮被标记失败，主轮未触发——跨轮不一致，同为竞态特征。

## 关联

与 #443（channelSelect waiter 陈旧解引用，已随 0f7c004f5 加固落库）同属唤醒/注销竞态家族；
本票指向 socket close 与停放唤醒的交接路径，是该次加固未覆盖的兄弟路径。

## 影响面

socket 在协程停放等待期间被关闭的时序窗口触发进程级中止（非可捕获异常），下游事件循环
类应用在该时序下会整进程崩溃。

## 根因方向

按 `docs/agents/tsan.md` 在 Linux 主机跑 ThreadSanitizer 复现（macOS arm64 无 TSan）；
对照 crash dump 事件环的 tag 序列定界 close 与 wake 的交错点。检查 socket close 时对停放
waiter 的唤醒/注销是否与 #443 相同的"注销后仍被投递"形态（`dead` 标记与投递完成）。

## 复现命令

```sh
# macOS 上重复直跑至崩溃（约 1/4 概率）：
timeout 120 output/bin/al tests/coroutine/test_co_socket_close_wake_race.al
# Linux 主机：全量套件 Single-Worker / Forced-Parallel 轮触发
```

## 验收

测试在 macOS 连续 20 次直跑无崩溃，Linux 全量套件各轮不再出现该测试失败；#443 的加固
回归保持绿。

## 验证结果

macOS Release 代表二进制连续直跑 20 次，全部输出
`PASS socket close-vs-recv-wake race`，未出现 SIGABRT、SIGSEGV 或 watchdog 超时。
单 worker、默认和 forced-parallel 的 socket 代表守卫均通过。
