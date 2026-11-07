# tofix_issue_196 — trim_count 挂起 / ut_event 收集器 wedge：DeferFree 双退役判定 O(n²)

## 根因（定案）

引入提交 `f13f2aee` 的双退役取证判定在 `SlabAllocator::DeferFree` 里对
`deferredFrees_` 做**逐 push 线性全扫**，且全程持有 `pageMutex_`。deferred 列表
每轮 GC quorum 才 drain 一次，两轮之间容器 churn（attrs 表、dict 条目、
vector<Slot> 载荷）可退役数十万缓冲——总成本 O(n²)，单是 trim/count 循环即在锁内
停滞数分钟量级，表现为：

1. `benchmark/string/trim_count.al` 无限挂起（1M 次迭代）；
2. atui `ut_event` 分配 churn 中收集器「无进展」——VM 线程实际阻塞在本锁的扫描里，
   watchdog 先报 hold 后判 wedge abort（与 `747cefbb` 会合化无关，已按单内对照表排除）；
3. 本会话 macOS 全量门禁 `ut/safepoint_pool` 超时红（UT 预算 10s，churn 探针被
   同一扫描拖到 7.7s/6.0s，累计 >20s）。

## 修复（`6c0fa15a`）

- `SlabAllocator::DeferFree`：线性全扫改为**已退役邮戳**——把
  `kDeferredRetireMagic` 写入缓冲（已析构）载荷首 qword；二次退役读到邮戳即走
  原有的受控取证 bust（`[SLABDEFER] double retire` + backtrace）。O(1)/push。
- `DrainDeferredFrees`：移出列表后在锁内清戳，再解锁 Free——freelist 复用的槽位
  不会带着陈旧邮戳，下一次合法退役不会误报。空指针/小于 8 字节的缓冲跳过戳记
  （保持原行为，只失去该形态的检测）。
- 语义保持：双退役判定覆盖面与原实现相同（同一轮内同指针二次退役必捕；跨轮
  退役经 drain 清戳 + freelist 链接覆写后不复存在陈旧指纹）。

## 验证记录（2026-10-20）

- `timeout 60 output/bin/al --bytecode-cache=disable benchmark/string/trim_count.al`：
  0.345s 输出 32000000，rc=0（修复前挂起 >120s，exit 124）。
- `ut/safepoint_pool`（当前源码重打包 lang archive）：churn 探针
  parallel 7744ms→552ms、single-worker 5997ms→637ms，整 UT 2.27s（10s 预算内，
  门禁红消除）。
- `bash tests/run.sh --only gc --fresh` 全绿（含 burst_threshold_cap、
  slab_refill_churn、bigstring_container_churn）。
- 全量门禁随批次统一执行。

## 状态

tofix（等待蓝军验收）

## 2026-10-21 补记：bigstring 判定显形与本批缓解

O(n²) 扫描去除后语料提速 ~20x，`bigstring_container_churn` 的 grace 存量池
（不可达 rc≥1 字符串 × 轮次间隔，见 tofix_issue_191.md 2026-10-21 节）不再被
拖慢掩盖——其判定由 PASS（斜率被拖慢钉在限内）转为 FAIL_LEAK，属显形而非回归。
本批 `d6682c96`（retired-bytes 压力旁路 + 守卫内阈值行程即请求 round）将该族
峰值显著压低（string_join 670MB→290MB），判定归 #191 引用核算专项收口。
