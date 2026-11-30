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
