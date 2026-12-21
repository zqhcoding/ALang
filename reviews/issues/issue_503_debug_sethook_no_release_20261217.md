# Issue #503: [语言运行时/低] debug.setHook 没有注销接口

- **分类**: 语言运行时（debug 模块 / 回调持有对称性）。
- **风险**: 低。单个回调槽位，持有上界为一次注册。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_503_resolved.md`）。原状态记录：tofix（2026-12-17 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_503.md`）

## 现象

`debug.setHook(fn)` 把回调存入 VM 的 `debugCallback_`（`lang/c/vm/module_api.cc:1877-1881`），模块
未提供任何清除函数，`setHook(void)` 抛错（`tests/debug/test_debug_hooks.al:34-35`）。规范要求注册
监听时持强引用的 API 必须提供对称的注销接口（SPEC §17），这是本次审计范围内唯一的违例。对照：
`sys.setTrace` 有 `sys.clearTrace()`。

## 影响

- 调试适配器替换钩子时旧回调无法释放；注册后无法回到"无钩子"状态。

## 修复方向

提供 `debug.clearHook()`（或允许 `setHook(void)`），语义与 `sys.clearTrace()` 对齐；守卫断言清除后
旧回调释放且再次注册可用。
