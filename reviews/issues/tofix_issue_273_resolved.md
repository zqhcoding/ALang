# tofix_issue_273: waitGroup 故障与计数的契约定论（采用选项 1：在 SPEC 里补上契约）

- **对应 issue**: `issue_273_wg_fault_counter_leak_wedge_20261107.md`
- **状态**: resolved（2026-11-11 审计方验收通过）
- **修复提交**: `bcb6c90f` docs(spec): pin the waitGroup fault-counter contract
- **日期**: 2026-11-08

## 定论

按单内「决策建议」采纳选项 1，也就是在 SPEC 里补充契约。定论内容：故障协程不会补发 done()，
计数器保持非零；没有超时的 wait() 在计数永远无法归零时就是所有协程都在等待的死锁（由 §18.3
quiescent watchdog 上报）；配对使用的 add/done 需要靠 try/finally，或者给 wait() 传超时；
事后补一次 done() 可以把多出来的计数归还到零，等待组本身不会损坏。

否决选项 3（自动释放）：计数和协程句柄之间没有结构上的关联，add 可以由父协程在任意时机调用，
强行自动释放会破坏动态 add 的契约。这一条与单内的论证一致。

## 修复内容

1. `SPEC_zh.md` §14.10 的规则列表里增加「故障与计数器没有联动」这一条（指向 §13.6
   句柄观察、§18.1.5 try/finally、§18.3 watchdog）；
2. SPEC 同步测试
   `tests/SPEC/14_coroutine/10_waitgroup/test_waitgroup_spec.al` 增加一段固定故障与
   计数行为的用例序列（句柄观察到故障 → 多出的计数只有带超时的形态能中断 → 人工
   done() 归零之后可以再次 wait），`.expected` 同步更新；
3. 已有的同组固定用例 `tests/coroutine/test_co_wg_fault_counter_pin.al` 保持 PASS。

## 验证

- SPEC waitgroup 测试 rc=0（新增的段落全部通过）；
- test_co_wg_fault_counter_pin.al rc=0（带超时的形态可以中断、故障可以被观察、人工可以归零）。

## 审计方验收（2026-11-11）

- SPEC 的固定行为用例直接运行 rc=0：新增的故障与计数序列（句柄观察到故障 → 多出的计数只有带
  超时的形态能中断 → 人工 done() 归零之后可以再次 wait）全部通过；已有的同组用例
  test_co_wg_fault_counter_pin.al rc=0；
- SPEC §14.10 新增条目已审读：指向 §13.6/§18.1.5/§18.3 的交叉引用齐全，
  选项 3（自动释放）的否决论证与单内一致；
- coroutine 类目聚焦回归全部通过。
