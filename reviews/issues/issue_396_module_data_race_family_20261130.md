# Issue #396: [并发·高] 模块级数据竞争家族（json 全局 marker/math.random/NdArray/字符串下标缓存/getpwnam）

- **分类**: 原生模块（线程安全）
- **风险**: 高（并行模式下协程解析/随机数/数组读写互踩：串改结果、悬垂读、非复现序列）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现（json marker 为进程级静态指针指向栈局部）；P3 批次）

## 家族清单

1. `json.parse` 数字改写经进程级 `g_intMarker/g_floatMarker` 指针（指向各 worker 自己的栈局部）：worker A 置位后 worker B 解析普通文档把它清 null → A 把整数解码成字符串；B 也在改写时 A 读悬垂栈。cJSON 全局 error 同型静态。
2. `math.random` 单个无锁 mt19937 跨 worker 共享：UB 竞态 + `seed(n)` 复现性失效。
3. NdArray 无锁：两协程 `fill/sum` 并发 → 撕裂读。
4. 字符串下标 anchor 缓存（subCacheIdx/subCacheOff 两个独立 mutable 字段）：跨 worker 同时下标同一字符串可拿到错位 (idx, off) 对。
5. `path.expandUser` 的 `getpwnam`（非重入静态缓冲）：两协程并发展开 `~user` 互踩。

## 修复方向

json marker 改 thread_local 或调用参数传递；Rng 改 thread_local 实例（seed 作用于主实例 + 文档化）；NdArray 加锁或文档化"单写者"；anchor 缓存合并为原子对或去除；getpwnam_r 化（fs 已是）。守卫：TSan/并行压测守卫各一（解析串改计数、seed 复现、fill/sum 并发、共享串下标正确性）。
