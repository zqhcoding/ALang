#273 — [协程/契约·中] waitGroup 计数与协程故障无联动：故障协程丢失 done()，无超时 wait() 永久楔死（watchdog 兜底 abort）

- **分类**: 协程运行时（waitGroup × 故障语义）——契约缺口 + 楔死形态
- **风险**: 中：`wg.add(1)` + `co { … }`（体内任何未捕获异常）+ `wg.wait()`（无超时）= 确定性全睡楔死，30s 后 watchdog abort 全进程；自然写法极易踩中（Go 中等价代码由 panic 直接带崩进程，显形更快更明确）
- **日期**: 2026-11-07（蓝军弱引用竞态抖动探针误伤发现）
- **状态**: **resolved（2026-11-11 蓝军验收通过）**——`bcb6c90f` 定案选项 1 落地：SPEC §14.10 故障-计数契约 + SPEC 钉测全过，见 tofix_issue_273_resolved.md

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

- 故障即时上报在案（`TypeError: unhandled exception in coroutine: …`，#95 故障
  投递契约工作正常），退出前 dump 亦列出 `Unobserved Coroutine Faults`；
- 但计数器不随故障释放 → `wg.wait()`（无超时）永不返回 → quiescent watchdog
  30s 后 `DumpAndAbort`（rc=134，全进程）；
- 带超时形态 `wg.wait(1000)` 正常抛 `TimeoutError`（唯一的自Protect 手段）；
- 计数器泄漏为永久性：事后单次 `done()` 可归零（守卫钉测确认），组本身不损坏。

## 源码证据

- `lang/c/vm/core/coro/`（FinishCoro 故障终态不关联任何 waitGroup 登记——计数
  是用户层对象，与协程句柄无结构化关联，属设计使然）；
- SPEC 引用：`SPEC_zh.md` §14.10（waitGroup 规则列表无故障条目）、§14.12
  （all-asleep 死锁由 quiescent-pump watchdog 上报——当前行为即按此兜底）。

## 复现测试用例

- `tests/coroutine/test_co_wg_fault_counter_pin.al`（**钉测 PASS**：超时形态可中
  断、故障经句柄可观察、泄漏计数可由人工 done() 归零——钉住现存契约的幸存面）
- 最小楔死复现（勿入套件——守卫自身会挂死）：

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

1. **SPEC 补契约**（最小处置）：§14.10 增补「故障协程不执行 done()；无超时
   wait() 在计数永不能归零时即 all-asleep 死锁（§14.12 watchdog 上报）；配对
   add/done 需 try/finally 保护」；
2. **诊断增强**（可选）：waitGroup wait 挂起且全部协程终态非 RUNNING 时，
   watchdog dump 已含 Unobserved Faults 面（现状够用，无增量）；
3. **自动释放**（不建议）：计数与协程无结构化关联（add 由父协程任意时机调
   用），无法可靠归属——强行为止会破坏动态 add 契约。
