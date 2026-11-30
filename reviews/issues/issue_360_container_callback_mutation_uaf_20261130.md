# Issue #360: [vm·高] 容器遍历期间回调修改源容器 → UAF/死循环

- **分类**: VM 内置类型（遍历与变更互斥）
- **风险**: 高（map/filter/reduce 回调内 append/put/clear 触发 vector 扩容或 rehash，迭代引用悬垂 → 堆破坏；for-in 插入使循环永不终止）
- **状态**: resolved（2026-11-30，本提交）：map/filter/reduce 改为回调前内容快照（rooted VM 容器，TempRootGuard 持根，元素经 GC tracing 保活，覆盖 pop-and-drop 形态）；for-in 容器路径新增 ForInBound 指令在循环进入时定格存活条目数（kCompilerSemanticsVersion 3→4），AdvanceIterator 容器类同步加 bound；OrderedHashMap/FlatHashSet 新增 OrdinalAt 真活序游标（修复边删边遍历的游标错位跳条目）。语义定案写入 SPEC（§5.2.2、§9.7.19、§11.5.14）；tests/control_flow/test_for_iterators.al、test_iterator_rebind_live.al 中固化旧"跟随增长"语义的两块按定案更新。
- **证据**: 修复前三个守卫在 release 树复现缺陷面——list/dict map 出现 NameError: variable 'x'/'v' used before initialization（悬垂 elem/v 作为回调实参，即 UAF 面），set map r.len=12（跟随增长）；for-in append/put 死循环。修复后 tests/list/test_list_callback_mutation.al、tests/dict/test_dict_callback_mutation.al、tests/set/test_set_callback_mutation.al、tests/SPEC/5_control_flow/2_loop/2_for_in/test_for_in_entry_bound.al 全过；金丝雀（AL_GC_LEAKCANARY=1）三守卫 leak objects=0；焦点回归 --only list,dict,set,builtin,control_flow,functions,class,basic,operators,gc,coroutine 七轮 548+177+74×4 全 PASS，--spec SPEC 套件 74 全 PASS。
- **日期**: 2026-11-30

## 现象

1. `list.map/filter/reduce` 持有 `data.elements` 引用并逐元素 `CallFunctionAndReturn`；回调内 `arr.append` 触发 push_back 扩容，range-for 的 end 与 elem 引用悬垂（读已释放槽并对悬垂头做 GcRef/GcUnref）。`clear` 同理。
2. `dict.map/filter/reduce` 经 `ForEach` 遍历 `entries_`；回调内 `d.put` 过载因子越 0.5 触发 Rebuild（swap 释放旧缓冲）→ 悬垂；`d.pop`×N 触发压缩 Rebuild 同理。
3. `for k : d { d[k+"x"] = 1 }`：cursor 每轮 +1 而 Size() 实时增长 → 永不终止、内存无界增长；list 同型。
4. `dict.reduce` 以 `iter != entries.end()` 逐轮重判，回调 put 的新条目被遍历到（跟随新增）；Rebuild 发生时迭代位置静默错位（跳/重）。

## 影响

常规函数式写法可触发堆破坏（不可控崩溃）或死循环；SPEC 未禁止回调修改容器，故实现必须保证安全而非依赖用户纪律。

## 修复方向

遍历前快照（key/索引快照或元素值拷贝），回调修改不影响遍历；或回调期间持变更锁并在容器锁内拒绝回调（与"容器锁内拒绝嵌套阻塞"一致的策略，快照方案更友好）；for-in 与 reduce 语义按 SPEC 定案（快照遍历原集合）。守卫：各方法回调内 append/put/clear 矩阵，断言结果正确、遍历终止、ASan 干净。
