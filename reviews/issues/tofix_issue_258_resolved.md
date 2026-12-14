# tofix_issue_258: TSan 残留竞争族三件：族 B 原子化 / 族 A upvalue 关闭协议 / 族 C 定论文档化

- **状态**: tofix（2026-11-05 修复合入，待审计方验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_258_tsan_sweep_residual_race_families_20261103.md`；现场排查协议同
  `docs/agents/tsan.md`（套件 runner 不回收 stderr，逐用例直跑甄别）

## 族 B：JIT LoopTick 计数器（已修复）

`gJitLoopTickCounter` 改 `std::atomic<int64_t>`（relaxed store 于
`LangJitLoopTick` 再武装；`static_assert(is_always_lock_free)` 保证对象表示不变：
两个发射器内联其地址与既有 load/dec/store 指令序列，JIT 代码零改动）。
漂移语义注释结论：两个 M:N worker 同时进入慢路径，JIT 侧的普通 RMW（TSan 无法
插桩 JIT 码）竞争该字；丢失递减或外来再武装只会延迟单个 worker 的下一次 tick，
启发式让出不影响正确性。per-scheduler-thread 计数器仍是完整形态，但需要改动两套
架构的发射器，收益又仅限启发式，因此继续搁置。

验证：`test_co_introspection.al` TSan ×3 全 rc=0 零报告（前 rc=139 + 1 报告）。

## 族 A：upvalue 关闭/读取并发（已修复）

原 `bool isClosed` 的裸写序列（`heapValue = *stackPtr; isClosed = true;
stackPtr = nullptr`）与跨线程 `InstLoadUpvalue/InstStoreUpvalue` 的
`isClosed ? heapValue : *stackPtr` 竞争：读侧可越过关闭写拿到已置空的
stackPtr（空解引用）或撕裂的 heapValue；`~HeapFrame`（GC 释放 parked 帧）与
pop 期关闭还可能双写同字段。

修复：`Upvalue` 引入关闭状态机 + 读者 pin——

- `closeState`：`kUvOpen(0) / kUvClosing(1) / kUvClosed(2)` 原子三态；
- `readers`：open 分支读者在解引用 `*stackPtr` 前 pin、拷出后 drop；
- `Upvalue::CloseNow()`：CAS open→closing（拦住新 open 读者）→ 自旋排空
  readers → `heapValue = *stackPtr` → 发布 closed（release）→ 清 stackPtr；
- 读/写侧先 pin 再读状态：读到 open 态就在 pin 保护下读栈槽，因为关闭被 pin 排除；
  读到 closing/closed 态就先 drop pin，等发布后再读稳定的 heapValue。closing 的自旋
  等待不持 pin，因此没有死锁；
- `CloseUpvaluesForFrame`、`~HeapFrame` 两处关闭点统一走 `CloseNow()`（并发
  第二关闭等发布而非竞争写）；`release()`、cell 捕获 birth-closed、GC 六处
  tracer 读点全部迁移到状态机（tracer acquire 读：closed 取 heapValue，
  其余取 stackPtr——closing 态 stackPtr 仍有效）。

安全性前提核验：全部关闭点均在 `PopFrame()` 之前（vars 存活期内完成排空与
物化），发布后读者不再触 stackPtr，`PopFrame` 析构 vars 无窗口。线性化论证：
读者 pin（RMW）先于其状态读，关闭者的排空自旋在读态返回 open 的情形下必然
看到该 pin（inc < load < CAS 全序）。

验证：`test_co_timer_closure_capture.al` TSan ×3 rc=0 零报告（前 rc=139 +
2 报告）；`test_co_anonymous_forms.al` 的关闭形态报告消失。

## 族 C：跨协程共享可变状态（结论：语言层不承诺，文档化）

`test_co_anonymous_forms.al` 的残留 TSan 报告归因为 15b 共享循环绑定
（`for it : items { co { return it * 10 } }`：主线程 for-in 推进写 `it` 槽 ×
worker 经开放 upvalue 读 `it`）。反汇编确认写点为 owner 变量槽的 Slot
move-assign（kTagMisc park 序列），不是关闭路径。撕裂读可致引用计数失衡
（旧值 unref 与读者 retain 竞争），表现为 rc=139，属族 C 用户级别名的运行时后果。

结论：语言层不承诺「不同协程并发读写同一可变状态安全」（对象属性、闭包捕获变量、
容器内容同受此规则）。撕裂读或过期读是较轻的后果，引用计数失衡会导致崩溃。
需要共享就必须由使用方同步，推荐 channel，也可用 atomic 或 mutex；只读共享不受限。
该结论已写入 `SPEC_zh.md` §14.5 与 `SPEC_en.md` 对应节（「跨协程共享可变状态的一般
规则」警告块）。本族的处理由此转为补文档，已补充完毕。`test_co_shared_object_race.al`
的 TSan 报告自此属于已文档化 UB 的预期呈现（release 语义不变）。

## 验证汇总（本机 macOS arm64，变基含上游 92b20596/757ee629 后重跑）

- TSan：族 B/A 守卫各 ×3 均 rc=0 零报告；mn_chaos / mn_sleep_churn /
  select_churn_scaled 抽测零报告；anonymous_forms 残余 1 份，即族 C 已文档化
  的竞争（15b 形态，属预期）。
- release（全量重建）：jit+coroutine 239/239 连跑 2 轮；gc+coroutine
  223/223 连跑 2 轮；mem_suite 29/29（上游切片/平表与本批协议共存）。
- 一次 `test_co_platform_console.al` round-1 预算超时（30s）属于环境性单次抖动，
  不是本批回归：单跑 0.03s 连做 3 次通过，套件 harness 复跑 3 次通过，
  复跑全类目 223/223。

## 遗留

- 族 B 的 per-scheduler-thread 计数器（完整 M:N 形态）维持搁置，注释已有结论。
- 族 C 的运行时 GC 安全加固（读侧 hazard pin 全面化）不做，理由见上文语言层
  边界划分。
