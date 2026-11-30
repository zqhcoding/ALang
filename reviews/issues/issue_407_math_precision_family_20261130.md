# Issue #407: [math·中] math 精度/溢出/统计家族（int64 经 double/lcm 溢出/dict 当空表/pow NaN/seed 截断）

- **分类**: math 模块
- **风险**: 中（>2^53 整数运算丢精度且近 INT64_MAX 转换 UB；lcm 回绕；统计函数把非列表当空表）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. `sum/prod/clamp` 把 int 元素转 double 收集再 `static_cast<int64_t>` 转回：>2^53 丢精度（`sum([2^53+1, 1, 2])` 差 1）；[2^63-1024, INT64_MAX] 区间转换 UB（arm64 饱和、x86 负值）。min/max 有全 int 快路径，这三个没有（与已修的 list.sum 同族）。
2. `lcm` 乘法无溢出检查（`IntMulOverflow` 已存在，prod 用了 lcm 没用）：`lcm(2^62, 3)` 回绕负值、`lcm(2^32, 2^32)` 得 0。
3. `sum/prod/mean/variance/stddev/median` 只查 OBJECT 不查容器类型：dict/set 走 ApiListIter 静默零迭代——sum=0、prod=1、mean 误报"空表"（SPEC：TypeError）。
4. `pow(-2, NaN)`：`trunc(NaN) != NaN` 恒真 → DomainError（IEEE/C 是 NaN）。
5. `seed(n)` 截断低 32 位（`seed(n)` 与 `seed(n+2^32)` 同序列，未文档化）。

## 修复方向

全 int 输入走 int64 路径（prod/lcm 用溢出检查 → OverflowError）；容器类型校验（TypeError）；NaN 指数走 IEEE；seed 行为文档化或全宽。守卫：五形态。
