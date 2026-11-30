# Issue #359: [vm·致命] list.slice/下标切片步长溢出 → 越界读崩溃

- **分类**: VM 内置类型（切片）
- **风险**: 致命（`a.slice(5, 6, 9223372036854775807)`：首元素产出后 `5 + INT64_MAX` 回绕为负，`elements[负]` 越界读 ~9EB 偏移 → 段错误）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。修复：四处切片循环统一在进入循环前把 |step| 钳到跨度宽度（`a > MAX/b` 同理——钳制后 i+step 恒落在 [end,start] 区间内，序列不变、零回绕）；覆盖 list.slice（list_methods.cc）、下标切片 list/bytes/string 三形态（attr.cc LoadSlice；bytes 负向的 `i += step` 与 string 负向的 stepMag = -step 回绕一并消除）。A/B：旧二进制 slice(5,6,INT64_MAX) 越界读段错误，新二进制正常产出单元素。守卫 `tests/list/test_list_slice_step_overflow.al`（8 个溢出形态 + 3 个常规步长不变断言）；list/array/string 焦点回归绿）

## 现象

`list_methods.cc` slice 与 `attr.cc` 下标切片（LoadSlice）的循环 `for (ssize_t i = start; i < end; i += step)` 无步长钳制：正步长溢出回绕为负继续满足 `i < end`；负步长变体 `a.slice(5, 0, INT64_MIN)` 回绕为正越界同型。

## 影响

常规代码可用极大步长触发进程崩溃。

## 修复方向

步长在进入循环前与剩余区间做有符号安全推进（按剩余计数递减而非累加，或钳 step 到区间宽度）；下标切片同修。守卫：正/负两个溢出步长负向，断言 IndexError/ValueError 而非崩溃。
