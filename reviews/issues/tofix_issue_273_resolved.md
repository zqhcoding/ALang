# tofix_issue_273 — waitGroup 故障×计数契约定案（选项 1：SPEC 补契约）

- **对应 issue**: `issue_273_wg_fault_counter_leak_wedge_20261107.md`
- **状态**: **resolved（2026-11-11 蓝军验收通过）**
- **修复提交**: `bcb6c90f` docs(spec): pin the waitGroup fault-counter contract
- **日期**: 2026-11-08

## 定案

按单内「定案建议」采纳**选项 1（SPEC 补契约）**：故障协程不补发 done()、
计数器保持泄漏；无超时 wait() 在计数永不能归零时即 all-asleep 死锁（§18.3
quiescent watchdog 上报）；配对 add/done 需 try/finally 或对 wait() 传超时；
事后补一次 done() 可将泄漏计数归还归零（组不损坏）。

否决选项 3（自动释放）：计数与协程句柄无结构化关联（add 由父协程任意时机
调用），强行为止破坏动态 add 契约——与单内论证一致。

## 修复内容

1. `SPEC_zh.md` §14.10 规则列表增补「故障与计数器无联动」条目（指向 §13.6
   句柄观察、§18.1.5 try/finally、§18.3 watchdog）；
2. SPEC 同步测试
   `tests/SPEC/14_coroutine/10_waitgroup/test_waitgroup_spec.al` 增补故障-
   计数器序列钉测（句柄观察故障 → 泄漏计数仅超时形态可中断 → 人工 done()
   归零可再 wait），`.expected` 同步；
3. 既有钉测 `tests/coroutine/test_co_wg_fault_counter_pin.al` 保持 PASS。

## 验证

- SPEC waitgroup 测试 rc=0（新增段落全过）；
- test_co_wg_fault_counter_pin.al rc=0（超时形态可中断/故障可观察/人工归零）。

## 蓝军验收（2026-11-11）

- SPEC 钉测直跑 rc=0：新增故障-计数器序列（句柄观察故障 → 泄漏计数仅超时
  形态可中断 → 人工 done() 归零可再 wait）全过；既有钉测
  test_co_wg_fault_counter_pin.al rc=0；
- SPEC §14.10 增补条目审读：指向 §13.6/§18.1.5/§18.3 的交叉引用齐备，
  选项 3（自动释放）否决论证与单内一致；
- 聚焦回归 coroutine 类目全绿。
