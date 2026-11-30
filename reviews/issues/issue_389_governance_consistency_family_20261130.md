# Issue #389: [vm·中] 治理一致性家族（sys.exit 可捕获/保护信号 doorsOpen 误拒/native.load 查询绕过白名单）

- **分类**: 治理（判定一致性）
- **风险**: 中（同语义入口行为分叉；查询 API 与真实门控判定相反）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 家族清单

1. `sys.exit` 抛 SystemExit 不带 uncatchable 标记（`exit()` 内置在门控启用时置位）：`--permission` 下 `try { sys.exit(3) } catch e {}` 继续运行，SPEC 承诺门控 SystemExit 旁路 catch。
2. 保护信号（SIGTERM/SIGINT/SIGQUIT/SIGUSR1/SIGUSR2）拒绝分支不查 doorsOpen：`--no-eval` 独门模式（其余能力全开）下 `enableSignals(["SIGUSR1"])` 抛 CapabilityError，与"门保持开"条款矛盾。
3. `CheckCapability("native.load", mod)` 走 CheckToggle（只看 nativeAll），不查 allow-native 白名单：真实加载判定用 CheckNativeModuleLoad（查白名单）——查询结果与实际判定相反（白名单授权的模块查询报拒绝，audit 模式还多发假事件行）。

## 修复方向

sys.exit 按门控状态置 uncatchable；保护信号分支对齐 doorsOpen；CheckCapability 的 native.load 走 CheckNativeModuleLoad。守卫：`--permission` 下 sys.exit 退出码、`--no-eval` 下保护信号放行（非保护仍拒）、白名单模块查询返回 0。
