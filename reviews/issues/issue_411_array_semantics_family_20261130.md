# Issue #411: [array·中] array 语义家族（matmul 零跳过/inverse 阈值/full 形状丢元素/set 错位/linspace 类型/单参 reshape/NaN/T 环岛）

- **分类**: array 模块（数值与契约）
- **风险**: 中（数值结果错误/契约与 SPEC 相悖；含一个测试钉住与 SPEC 相反行为的错位面）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. `matmul` 跳过零左因子：`0 × NaN/inf` 应为 NaN，实得 0（numpy 语义传播）。
2. `inverse/det` 硬编码 pivot 阈值 1e-12：1e-20 尺度可逆阵被判奇异（det 0、inverse ArithmeticError）。
3. `full([2.5, 3], v)`：形状列表非 int 元素静默丢弃 → 1D 长度 3（SPEC TypeError）。
4. 1D `set(0, 1, 9)`：写 `args[1]` 丢弃 9（应 TypeError，2D 分支正确）。
5. `linspace` num<1 抛 TypeError（SPEC ValueError；`test_array_signal_contracts.al` 钉住与 SPEC 相反的行为——按裁决以 SPEC 为准修实现并改守卫）。
6. `ndarray(非 list)` 抛 ValueError（SPEC TypeError）；dict/set 经 ApiListIter 静默零迭代误报"empty list"（未用 GetContainerKind）。
7. 单参 `reshape(2)` 推断列（SPEC 要求双参齐全，TypeError）。
8. `max/min` 不传播 NaN（除非 NaN 居首）；`.T` 是急切快照且与源互指 → rc 模式永久引用岛 + 双倍内存。

## 修复方向

逐项按 SPEC/数值语义修正；#5 同步改守卫与 SPEC 表述一致性；.T 评估惰性或破环。守卫：八形态（含 NaN 传播矩阵、尺度化矩阵可逆性）。
