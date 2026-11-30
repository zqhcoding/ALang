# Issue #375: [vm·中] TailCallSelf 省略默认参数置未初始化；无递归上限；跳过参数校验

- **分类**: VM 融合指令（尾调用）
- **风险**: 中（尾递归 + 省略默认参 → NameError；尾递归死循环不报"maximum recursion depth"；递归调用参数类型错误静默）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

`TailCallSelf` 把 `vars[argc..numVars)` 置 Slot()（未初始化），而基础 CallDirect 路径按 `argDefaults` 填默认值；pass 融合自调用 + return 时对 argc < 参数个数无检查。同时该路径无递归深度上限（PushFrame 守卫不可达：帧被复用）与 `ValidateParamTypes`。

## 影响

`function Walk(n, acc = 0) { if n == 0 { return acc } return Walk(n-1) }` 第二轮读未初始化 acc 报 NameError（非融合形式返回 0）；`Walk(2.5)` 型错误静默；无限尾递归挂死。

## 修复方向

融合时补默认值装载（或 argc 不足时放弃融合）；复用帧路径补递归深度计数与参数校验。守卫：省略默认参尾递归、尾递归深度上限可捕获、注解参数递归。
