# Issue #402: [vm·中] 全局函数越界/溢出家族（range 回绕死循环/repr 无界递归/iter 越界/assert 零参越界栈）

- **分类**: VM 全局内置函数
- **风险**: 中（死循环/栈溢出崩溃/越界读）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证 range 循环与 sorted 解码相邻代码；P2 批次）

## 家族清单

1. `range(start, end, step)` 近界计数器 `i += step` 有符号回绕：`range(INT64_MAX-1, INT64_MAX, 2)` 推入后回绕到 INT64_MIN 区间继续满足 `i < end` → 无界循环 + 内存增长；`range(1, 5, INT64_MAX)` 回绕产出 `[1, INT64_MIN, -1]`。
2. `repr()` 对自引用 list/dict 无界递归（print/str 有 depth≥10 截断，repr 没有）→ 原生栈溢出崩溃。
3. `iter()`/`next()` 于收缩的 dict/set：按计数重推导位置 + `operator++` 不钳 end → 越界读并把槽位垃圾当 Slot 复制（对悬垂指针 GcRef）；`for` 直接形式有界而显式 iter() 形式无界。
4. `assert()` 零参：`stackSize - 0` 越过活动区读一个槽（popped 槽按 invalid 读为真 → 通常静默通过；栈增长后读到未初始化内存按字符串标签解引用）。

## 修复方向

range 计数改为按剩余个数递减；repr 加深度界（复用 print 的截断渲染）；dict/set 迭代器钳 end 并对收缩语义定案（重启或 StopIteration，对齐 SPEC）；assert 零参 TypeError（对齐其余定参内置）。守卫：四形态（range 用快速回绕参数断言长度、自引用 repr 断言有界渲染、iter 收缩断言终止、`assert()` 断言 TypeError）。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。四形态复核：三处修复、一处经实测确认已被既有游标协议覆盖，代码提交见本节末尾。

1. range 回绕：循环改为按无符号计数驱动（span/step 的商进位），累加器只在序列内推进（最后一次不再前进），`range(1, 5, INT64_MAX)` 得 `[1]`（原产出 `[1, INT64_MIN, -1]` 回绕垃圾，近界步长不终止）；正负步长、INT64_MAX/MIN 边界全部覆盖。
2. repr 无界递归：ReprValue 增加深度参数并沿用 print 路径的深度界（≥10 层渲染 `<...>`），自引用 list/dict/set 有界渲染，不再原生栈溢出。
3. iter()/next() 收缩语义：实测确认已被游标协议覆盖——live-entry 序数游标（OrdinalAt 越界返回 end()）+ 创建时计数冻结（增长不扩程、收缩提前 StopIteration），游标所指条目被删时跳到下一活条目；无代码改动，守卫锁定四形态（dict/set 删除、增长冻结、游标命中删除项）。
4. assert() 零参：argsSize<1 时抛 TypeError（对齐内置函数定参契约）；SPEC 断言用例中"零参静默 no-op"的偏离记录同步改为 TypeError 契约断言（SPEC 正文"参数错误抛 TypeError"总则不变）。

验证：守卫 `tests/functions/test_global_overflow_bounds.al` 四形态全绿；聚焦回归 functions+basic+SPEC 104/104 ×2 全绿。
