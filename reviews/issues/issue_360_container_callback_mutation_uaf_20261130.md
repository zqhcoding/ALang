# Issue #360: [vm·高] 容器遍历期间回调修改源容器 → UAF/死循环

- **分类**: VM 内置类型（遍历与变更互斥）
- **风险**: 高（map/filter/reduce 回调内 append/put/clear 触发 vector 扩容或 rehash，迭代引用悬垂 → 堆破坏；for-in 插入使循环永不终止）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. `list.map/filter/reduce` 持有 `data.elements` 引用并逐元素 `CallFunctionAndReturn`；回调内 `arr.append` 触发 push_back 扩容，range-for 的 end 与 elem 引用悬垂（读已释放槽并对悬垂头做 GcRef/GcUnref）。`clear` 同理。
2. `dict.map/filter/reduce` 经 `ForEach` 遍历 `entries_`；回调内 `d.put` 过载因子越 0.5 触发 Rebuild（swap 释放旧缓冲）→ 悬垂；`d.pop`×N 触发压缩 Rebuild 同理。
3. `for k : d { d[k+"x"] = 1 }`：cursor 每轮 +1 而 Size() 实时增长 → 永不终止、内存无界增长；list 同型。
4. `dict.reduce` 以 `iter != entries.end()` 逐轮重判，回调 put 的新条目被遍历到（跟随新增）；Rebuild 发生时迭代位置静默错位（跳/重）。

## 影响

常规函数式写法可触发堆破坏（不可控崩溃）或死循环；SPEC 未禁止回调修改容器，故实现必须保证安全而非依赖用户纪律。

## 修复方向

遍历前快照（key/索引快照或元素值拷贝），回调修改不影响遍历；或回调期间持变更锁并在容器锁内拒绝回调（与"容器锁内拒绝嵌套阻塞"一致的策略，快照方案更友好）；for-in 与 reduce 语义按 SPEC 定案（快照遍历原集合）。守卫：各方法回调内 append/put/clear 矩阵，断言结果正确、遍历终止、ASan 干净。
