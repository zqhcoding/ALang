# tofix_issue_503 — debug.setHook 补上对称注销接口

- **对应缺陷单**: `reviews/issues/issue_503_debug_sethook_no_release_20261217.md`
- **状态**: 2026-12-17 开发方修复，待审计方验收

## 根因

`debug.setHook(fn)` 经 `SetDebugCallback` 持强引用存储回调，模块没有任何清除入口，
`setHook(void)` 按非函数参数抛 `TypeError`，违反注册/注销对称规则（对照 `sys.setTrace`/
`sys.clearTrace`）。

## 修复内容

- `debug.clearHook()`：新的注销接口，语义与 `sys.clearTrace()` 对齐。
- `debug.setHook(void)`：接受 void 参数并清除回调（原先抛错）；其余非函数参数仍抛 `TypeError`。
- 两者都走 VM 侧 `SetDebugCallback` 的空槽赋值：旧回调的引用随槽赋值释放，`debugActive_` 复算后
  钩子保持不激活，直到再次安装。不需要改动原生 ABI 表头（复用既有 `SetDebugCallback`）。
- 规范中英文同步：debug 模块函数表加 `clearHook` 行，`setHook` 行注明 void 清除形态，签名小节写明
  清除释放引用；既有守卫 `tests/debug/test_debug_hooks.al` 中"setHook(void) 抛错且钩子保留"的断言
  按新契约更新，并补 clearHook 与重装断言；SPEC 15_debug 契约测试补两段清除断言。

## 验证记录

- `tests/debug/test_debug_hooks.al` 全量通过（清除、重装、非函数参数仍抛错）。
- SPEC 15_debug 契约测试通过。
- debug 类目聚焦回归（多轮形态）全绿。
