# tofix_issue_196: trim_count 挂起 / ut_event 收集器 wedge：DeferFree 双退役判定 O(n²)

## 根因（定论）

引入提交 `f13f2aee` 的双退役检测判定在 `SlabAllocator::DeferFree` 里对
`deferredFrees_` 做逐次 push 的线性全扫描，且全程持有 `pageMutex_`。deferred 列表
每轮 GC quorum 才 drain 一次，两轮之间容器的反复创建与销毁（churn：attrs 表、
dict 条目、vector<Slot> 载荷）可退役数十万缓冲，总成本 O(n²)。仅 trim/count
循环就在锁内停滞数分钟量级，表现为：

1. `benchmark/string/trim_count.al` 无限挂起（1M 次迭代）；
2. atui `ut_event` 的分配 churn 中收集器看似「无进展」——VM 线程实际阻塞在本锁的扫描里，
   watchdog 先报 hold、后判定 wedge（卡死）并 abort（与 `747cefbb` 会合化无关，已按单内对照表排除）；
3. 本会话 macOS 全量验证 `ut/safepoint_pool` 超时红（UT 预算 10s，churn 探针被
   同一扫描拖到 7.7s/6.0s，累计 >20s）。

## 修复（`6c0fa15a`）

- `SlabAllocator::DeferFree`：线性全扫描改为已退役邮戳标记。把
  `kDeferredRetireMagic` 写入缓冲（已析构）载荷的首个 qword；二次退役时读到邮戳，
  即走原有的受控 bust 上报（输出 `[SLABDEFER] double retire` 和 backtrace）。O(1)/push。
- `DrainDeferredFrees`：把缓冲移出列表后，先在锁内清除邮戳，再解锁执行 Free。
  这样 freelist 复用的槽位不会带着陈旧邮戳，下一次合法退役不会误报。
  空指针或小于 8 字节的缓冲跳过戳记（保持原行为，只是该形态不再被检测）。
- 语义保持：双退役判定的覆盖面与原实现相同。同一轮内同指针的二次退役必然捕获；
  跨轮退役经 drain 清戳和 freelist 链接覆写后，不再存在陈旧标记。

## 验证记录（2026-10-20）

- `timeout 60 output/bin/al --bytecode-cache=disable benchmark/string/trim_count.al`：
  0.345s 输出 32000000，rc=0（修复前挂起 >120s，exit 124）。
- `ut/safepoint_pool`（当前源码重打包 lang archive）：churn 探针
  parallel 7744ms→552ms、single-worker 5997ms→637ms，整个 UT 2.27s（在 10s 预算内，
  验证红消除）。
- `bash tests/run.sh --only gc --fresh` 全绿（含 burst_threshold_cap、
  slab_refill_churn、bigstring_container_churn）。
- 全量验证随批次统一执行。

## 状态

tofix（等待审计方验收）

## 2026-10-21 补记：bigstring 判定暴露与本批缓解

O(n²) 扫描去除后语料提速 ~20x，`bigstring_container_churn` 的 grace 存量池
（不可达 rc≥1 字符串 × 轮次间隔，见 tofix_issue_191.md 2026-10-21 节）不再被
拖慢所掩盖。其判定由 PASS（斜率被拖慢压在限内）转为 FAIL_LEAK，属于问题暴露
出来，不是回归。本批 `d6682c96`（retired-bytes 压力旁路；守卫内达到阈值即请求
round）将该族的峰值显著压低（string_join 670MB→290MB），该问题的处理归入
#191 引用核算专项收尾。
