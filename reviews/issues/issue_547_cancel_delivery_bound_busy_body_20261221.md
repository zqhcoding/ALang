# Issue #547: [VM/协程-中] 没有任何 try 且永不让出的协程体收不到取消

- **分类**: 虚拟机运行时——协程取消的投递
- **风险**: 中。取消一个不进入 `try`、也不让出的协程后，该协程永远继续运行；等待它的
  `wait()` 超时，进程退出时的排空也永远不会结束
- **日期**: 2026-12-21
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方修复，待审计方验收，见 `reviews/issues/tofix_issue_547.md`）

## 现象（实测）

```bash
cat > /tmp/busy_cancel.al <<'EOF'
child = co (function() { while true { } })()
child.cancel()
EOF
timeout 15 output/bin/al /tmp/busy_cancel.al; echo "exit=$?"
```

修复前，默认的并行形态下进程一直不结束，`timeout` 在 15 秒后返回 124。把
`child.wait(5000)` 放在 `try` 里观察，得到的是 `TimeoutError`，不是 `CancelledError`。

## 期望

SPEC §14.2.3 规定，两种形态下取消的投递都不超过两个派发点。`cancel()` 返回 `true` 之后，
协程应当在一个有界的期限内以取消结束，等待它的观察者收到 `CancelledError`。

## 根因（已定位）

`lang/c/vm/core/coro/slice.cc` 在切片起点决定是否推迟取消的注入：协程当前不在任何 `try`
区域内时，把注入推迟一个切片，让围绕 `yield` 写了 `try` 的协程体在自己的取消点收到取消。
这个推迟本应每个取消请求只用一次，但实现上每个切片都会重新武装，判断条件是"当前没有
活跃的 try"。一个没有任何 `try` 的协程体每个切片都满足这个条件，于是每个切片都推迟，
取消永远不会注入。

该函数的注释写明"下一个切片在首条指令投递"，`lang/c/vm/coro_types.h` 中
`cancelWakePending` 的注释也写明"最多推迟一个切片"。实现与这两处注释以及 SPEC 不一致。

## 影响

`coScope` 超时后的快速失败会对仍在运行的子协程逐一取消，忙等形态的子协程因此不会被终止。
进程退出时，排空循环或工作线程会一直运行这种协程，进程无法结束。

## 修复

见 `reviews/issues/tofix_issue_547.md`。帧上记录"本次取消请求的推迟已经用过"，每个取消
请求最多推迟一个切片。首个切片等待第一个 `try` 帧的窗口也算作这一次推迟，投递因此不超过
两个派发点。

## 守卫

`tests/coroutine/test_co_cancel_busy_body.al`：三种形态（首次派发前取消、运行中取消、
长时间计算后才让出的协程体）下，`wait()` 都在超时之前以 `CancelledError` 返回。
