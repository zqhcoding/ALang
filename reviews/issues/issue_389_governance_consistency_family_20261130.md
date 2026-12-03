# Issue #389: [vm·中] 治理一致性家族（sys.exit 可捕获/保护信号 doorsOpen 误拒/native.load 查询绕过白名单）

- **分类**: 治理（判定一致性）
- **风险**: 中（同语义入口行为分叉；查询 API 与真实门控判定相反）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `1fa65a30`）

## 家族清单

1. `sys.exit` 抛 SystemExit 不带 uncatchable 标记（`exit()` 内置在门控启用时置位）：`--permission` 下 `try { sys.exit(3) } catch e {}` 继续运行，SPEC 承诺门控 SystemExit 旁路 catch。
2. 保护信号（SIGTERM/SIGINT/SIGQUIT/SIGUSR1/SIGUSR2）拒绝分支不查 doorsOpen：`--no-eval` 独门模式（其余能力全开）下 `enableSignals(["SIGUSR1"])` 抛 CapabilityError，与"门保持开"条款矛盾。
3. `CheckCapability("native.load", mod)` 走 CheckToggle（只看 nativeAll），不查 allow-native 白名单：真实加载判定用 CheckNativeModuleLoad（查白名单）——查询结果与实际判定相反（白名单授权的模块查询报拒绝，audit 模式还多发假事件行）。

## 修复方向

sys.exit 按门控状态置 uncatchable；保护信号分支对齐 doorsOpen；CheckCapability 的 native.load 走 CheckNativeModuleLoad。守卫：`--permission` 下 sys.exit 退出码、`--no-eval` 下保护信号放行（非保护仍拒）、白名单模块查询返回 0。

## 修复记录（2026-12-03）

1. **sys.exit uncatchable（项 1）**：`ApiThrowTypedErrorEx` 在 `typeName == "SystemExit"` 且 `CapabilityGateEnabled()` 时 `setUncatchable(true)`——与 exit() 内置同一规则，VM 侧单点覆盖全部原生模块的 SystemExit 抛出（无 ABI 改动）。门控下 try/catch 不可拦截（finally 照常），未捕获路径退出码 `.code` 契约不变；非门控保持可捕获。
2. **保护信号 doorsOpen（项 2）**：`CheckCapabilityVerdict` 的保护信号短路分支补 `policy.doorsOpen` 放行——对齐 `CheckToggle` 的独门模式形态（门全开仅 eval 例外）。SIGKILL/SIGSTOP 等不可等待信号仍走 ValueError（与门控无关的平台语义）。
3. **native.load 查询对齐（项 3）**：`CheckCapabilityVerdict` 的 NativeLoad 分支改走 `CheckNativeModuleLoad(res)`（含 allow-native 白名单 + denyModules + doorsOpen），与真实加载判定同源；audit 模式下白名单模块查询不再发假事件行。

守卫：`tests/safety/test_safety_governance_consistency.al` + 3 个 child 探针（门控 sys.exit 退出码 3 且不可捕获 + 非门控可捕获正控；--no-eval 下 SIGUSR1/SIGTERM 放行 + eval 仍拒；白名单模块 query 允许 + 陌生模块拒绝 + audit 无假事件）。A/B：旧码门控 sys.exit 被 CAUGHT。焦点回归 `--only safety,signal` 全绿。
