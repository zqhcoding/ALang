# Issue #375: [vm·中] TailCallSelf 省略默认参数置未初始化；无递归上限；跳过参数校验

- **分类**: VM 融合指令（尾调用）
- **风险**: 中（尾递归 + 省略默认参 → NameError；尾递归死循环不报"maximum recursion depth"；递归调用参数类型错误静默）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `a68ef484`）

## 现象

`TailCallSelf` 把 `vars[argc..numVars)` 置 Slot()（未初始化），而基础 CallDirect 路径按 `argDefaults` 填默认值；pass 融合自调用 + return 时对 argc < 参数个数无检查。同时该路径无递归深度上限（PushFrame 守卫不可达：帧被复用）与 `ValidateParamTypes`。

## 修复记录（2026-12-02）

`fused.cc` InstTailCallSelf 三项补齐：

1. **默认值装载**：省略的尾部参数按 `argDefaults` 经 `ConvertConstType` 填充；无默认值抛 missing-required `TypeError`（原为未初始化 Slot → NameError）。
2. **参数校验**：补 `ValidateParamTypes(selfCode, *frame_, argc, ...)`——注解参数在尾递归帧上仍校验。
3. **递归预算**：`Frame::tailCallDepth_`（coro_types.h）逐次自调用计数；融合指令与 `PushFrame`（vm.h）均按 `frameDepth_ + tailCallDepth_ >= maxFrameDepth_` 判限（同文案 RuntimeError）；PushFrame 重置计数，链后嵌套真实调用在同一虚拟深度触限。

守卫 `tests/functions/test_tail_call_self_contract.al` 三臂（多默认值填充 / `: int` 注解 2.5 → TypeError / 无界尾递归 → RuntimeError）；`AL_DUMP_CODE` 确证四形态均实际融合为 TailCallSelf（守卫用 `n + 1` 形态——`n - 1` 被 CallDirectLocalConstSub 提前吸收，不进尾调用 pass）。A/B：旧码 `Up(0)` → NameError（RED）、Spin 挂死（timeout 124）。焦点回归 functions/jit/class/coroutine 全绿。slice.cc 无 do_hot_TailCallSelf 副本，JIT 域无需同步。

## 现象

`TailCallSelf` 把 `vars[argc..numVars)` 置 Slot()（未初始化），而基础 CallDirect 路径按 `argDefaults` 填默认值；pass 融合自调用 + return 时对 argc < 参数个数无检查。同时该路径无递归深度上限（PushFrame 守卫不可达：帧被复用）与 `ValidateParamTypes`。

## 影响

`function Walk(n, acc = 0) { if n == 0 { return acc } return Walk(n-1) }` 第二轮读未初始化 acc 报 NameError（非融合形式返回 0）；`Walk(2.5)` 型错误静默；无限尾递归挂死。

## 修复方向

融合时补默认值装载（或 argc 不足时放弃融合）；复用帧路径补递归深度计数与参数校验。守卫：省略默认参尾递归、尾递归深度上限可捕获、注解参数递归。
