# Issue #411: [array·中] array 语义家族（matmul 零跳过/inverse 阈值/full 形状丢元素/set 错位/linspace 类型/单参 reshape/NaN/T 环岛）

- **分类**: array 模块（数值与契约）
- **风险**: 中（数值结果错误/契约与 SPEC 相悖；含一个测试钉住与 SPEC 相反行为的错位面）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，array 守卫与回归通过）。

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

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。八形态复核：七处修复、一处复核定案，代码提交见本节末尾。

1. matmul：移除零左因子跳过——0 × NaN/inf 按 IEEE/numpy 语义传播 NaN（原静默得 0）。
2. inverse/det：pivot 奇异性判定改为精确零（1e-12 固定阈值把 1e-20 尺度可逆阵误判奇异），1e-20 尺度阵 inverse 得 1e20、det 非零。
3. full：形状列表非 int 元素抛 TypeError（原静默丢弃成 1D）；dict/set 形状经容器种类检查拒绝。
4. 1D set：argc 必须恰为 2——set(0, 1, 9) 原写 args[1] 丢弃 9，现 TypeError。
5. linspace：num<1 改 ValueError（SPEC 异常表本就记载 ValueError；钉住相反行为的 test_array_signal_contracts.al 按裁决同步改为断言 ValueError）。
6. ndarray：参数类型检查前置（非 list 对象、dict/set → TypeError），dict/set 不再经零迭代误报"empty list"。
7. reshape：argc 必须恰为 2（单参推断列改为 TypeError；双参含 -1 通配不变）。
8. max/min：NaN 传播（任一元素为 NaN 即返回 NaN，numpy 语义）。.T 复核为无环：转置是独立克隆（Clone 后新对象），实测转置后源数据完好、无互指。

验证：守卫 `tests/array/test_array_semantics_family.al` 七形态全绿；聚焦回归 array+SPEC 18/18 ×2 全绿。
