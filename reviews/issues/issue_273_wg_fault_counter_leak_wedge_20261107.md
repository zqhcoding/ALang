#273 — [协程/契约·中] waitGroup 计数与协程故障没有联动：故障协程不再执行 done()，无超时 wait() 永久挂死（由 watchdog 保底 abort）

- 分类: 协程运行时（waitGroup 与故障语义）：契约缺口，表现为永久挂死
- 风险: 中。`wg.add(1)` 加 `co { … }`（体内任何未捕获异常）再加 `wg.wait()`（无超时），就会确定性地进入全睡挂死（wedge），30s 后 watchdog abort 整个进程。这种自然写法很容易踩中。Go 里等价代码会被 panic 直接带崩进程，问题暴露得更快也更明确。
- 日期: 2026-11-07。排查审计方弱引用竞态抖动探针时误伤发现。
- 状态: resolved，2026-11-11 审计方验收通过。`bcb6c90f` 实现定案选项 1：SPEC §14.10 的故障与计数契约，SPEC 回归测试全部通过，见 tofix_issue_273_resolved.md

## 观测行为（实测，macOS arm64 release）

```
wg = waitGroup()
wg.add(1)
co {
    x = void
    print(x.y)      # 未捕获 TypeError → 协程故障
    wg.done()       # 永不执行
}
wg.wait()           # 无超时 → 永久挂起
```

- 故障即时上报有记录（`TypeError: unhandled exception in coroutine: …`，#95 的故障
  投递契约工作正常），退出前的 dump 也列出了 `Unobserved Coroutine Faults`；
- 但计数器不随故障释放，`wg.wait()`（无超时）永不返回，quiescent watchdog
  在 30s 后执行 `DumpAndAbort`（rc=134，整个进程）；
- 带超时的形态 `wg.wait(1000)` 会正常抛出 `TimeoutError`，这是唯一的自我保护手段；
- 计数器泄漏是永久性的：事后单独调用一次 `done()` 可以归零（守卫测试确认），等待组
  本身没有损坏。

## 源码证据

- `lang/c/vm/core/coro/`：FinishCoro 处理故障终态时不关联任何 waitGroup 登记。计数
  是用户层对象，与协程句柄之间没有结构化关联，这是设计使然；
- SPEC 引用：`SPEC_zh.md` §14.10（waitGroup 规则列表里没有故障条目）、§14.12
  （all-asleep 死锁由 quiescent-pump watchdog 上报，当前行为就是按这一条保底）。

## 复现测试用例

- `tests/coroutine/test_co_wg_fault_counter_pin.al`（契约回归测试 PASS：超时形态可以中
  断、故障通过句柄可观察、泄漏的计数可以由人工 done() 归零——把现存契约中仍然可用的
  行为固定下来）
- 最小挂死复现（不要放进套件——守卫自身会挂死）：

```
cat > /tmp/wg_hang.al <<'EOF'
wg = waitGroup()
wg.add(1)
co {
    x = void
    print(x.y)
    wg.done()
}
wg.wait()
EOF
timeout 60 output/bin/al /tmp/wg_hang.al   # 30s watchdog abort, rc=134
```

## 定案建议（供所有者裁决）

1. SPEC 补契约（最小处置）：§14.10 增补「故障协程不执行 done()；无超时
   wait() 在计数永不能归零时即 all-asleep 死锁（§14.12 watchdog 上报）；配对
   add/done 需 try/finally 保护」；
2. 诊断增强（可选）：waitGroup 的 wait 挂起、且全部协程终态都不是 RUNNING 时，
   watchdog dump 已经包含 Unobserved Faults 部分（现状够用，没有增量）；
3. 自动释放（不建议）：计数与协程没有结构化关联（add 由父协程在任意时机
   调用），无法可靠归属；强行实现会破坏动态 add 的契约。
