# Issue #407: [math·中] math 精度/溢出/统计家族（int64 经 double/lcm 溢出/dict 当空表/pow NaN/seed 截断）

- **分类**: math 模块
- **风险**: 中（>2^53 整数运算丢精度且近 INT64_MAX 转换 UB；lcm 回绕；统计函数把非列表当空表）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，math 精度守卫与回归通过）。

## 家族清单

1. `sum/prod/clamp` 把 int 元素转 double 收集再 `static_cast<int64_t>` 转回：>2^53 丢精度（`sum([2^53+1, 1, 2])` 差 1）；[2^63-1024, INT64_MAX] 区间转换 UB（arm64 饱和、x86 负值）。min/max 有全 int 快路径，这三个没有（与已修的 list.sum 同族）。
2. `lcm` 乘法无溢出检查（`IntMulOverflow` 已存在，prod 用了 lcm 没用）：`lcm(2^62, 3)` 回绕负值、`lcm(2^32, 2^32)` 得 0。
3. `sum/prod/mean/variance/stddev/median` 只查 OBJECT 不查容器类型：dict/set 走 ApiListIter 静默零迭代——sum=0、prod=1、mean 误报"空表"（SPEC：TypeError）。
4. `pow(-2, NaN)`：`trunc(NaN) != NaN` 恒真 → DomainError（IEEE/C 是 NaN）。
5. `seed(n)` 截断低 32 位（`seed(n)` 与 `seed(n+2^32)` 同序列，未文档化）。

## 修复方向

全 int 输入走 int64 路径（prod/lcm 用溢出检查 → OverflowError）；容器类型校验（TypeError）；NaN 指数走 IEEE；seed 行为文档化或全宽。守卫：五形态。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。五形态全部修复（seed 按规范文档化路线），代码提交见本节末尾。

1. int64 精确路径：GetNumList 同步收集元素的确切 int64 值，sum/prod 的全 int 分支改用原值累加（IntAdd/IntMulOverflow 守卫），clamp 的全 int 分支直接 int64 比较——2^53+1 参与运算不再差 1，近 INT64_MAX 不再 UB。
2. lcm 溢出：每步乘法过 IntMulOverflow，回绕负值/归零改为 OverflowError；lcm(2^32, 2^32) = 2^32。
3. 容器校验：GetNumList 增加 GetContainerKind 检查（仅接受 list）——dict/set/plain object 抛 TypeError，不再静默零迭代。
4. pow NaN 指数：负底分数指数检查排除 NaN，NaN 指数到达 pow()（IEEE NaN 结果）。
5. seed：生成器为 mt19937（32 位种子）是既有事实，按"文档化"路线在 SPEC 的 math.seed 行为段明文记载 32 位截断（`seed(n)` 与 `seed(n + 2^32)` 同序列）；升级 mt19937_64 会改变全部既有随机序列，未采用。

验证：守卫 `tests/math/test_math_exact_int_family.al` 四形态全绿（seed 行为不变无需守卫）；聚焦回归 math+basic+SPEC 49/49 ×2 全绿。
