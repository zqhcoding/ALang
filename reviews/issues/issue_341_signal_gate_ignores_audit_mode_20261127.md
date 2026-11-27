# Issue #341: [CLI/门控·中] 信号门控忽略审计模式：--permission-audit 下普通信号与保护信号仍被拒绝

- **分类**: CLI 能力门控（`CapabilitySignalGateDenied` 专用查询 × 审计模式语义）
- **风险**: 中（`--permission --permission-audit` 的语义是"本应拒绝的判定改为 stderr 事件行并放行"；信号路径绕过了这一语义，普通信号在审计模式下直接抛 `CapabilityError`，宿主无法按"先观测后收紧"流程观察脚本的信号行为；保护信号同样被硬拒绝，与其余能力的审计行为不一致）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。信号专用查询 `CapabilitySignalGateDenied` 由通用 `CheckCapability` 取代：审计模式记录一条 `[CAPABILITY-AUDIT]` 事件行后放行（含保护信号）；非审计的门控运行仍无条件拒绝保护信号，普通信号需 `--allow-signal`。回归：`tests/safety/test_safety_signal_audit.al`；既有 `tests/safety/test_safety_signal_protection.al` 全绿）

## 现象

`module_api.cc` 中 `CapabilitySignalGateDenied` 的实现只看 `policy.signalAllow`，从不检查 `policy.auditMode`：

```cpp
return policy.signalAllow ? 0 : 1;   // auditMode 被完全忽略
```

signal 模块对该判定直接抛 `CapabilityError`。因此在审计模式下：

```bash
output/bin/al --permission --permission-audit child.al
# child.al: signal.enableSignals("SIGHUP") —— 抛 CapabilityError，且无审计事件行
```

既有审计测试（`tests/SPEC/20_governance/8_audit_mode/`）只覆盖 fs 写路径，信号路径无守卫，缺陷未暴露。

## 影响

- 审计模式下信号行为不可观测，宿主拿不到事件行，无法按观测结果逐步收紧 `--allow-signal`。
- 保护信号（SIGTERM/SIGINT/SIGQUIT/SIGUSR1/SIGUSR2）在审计模式下被硬拒绝，与 §20.8"审计模式不拒绝"的统一语义相悖。

## 根因方向

信号门控走了一条专用查询通道（返回 0/1/2 的模块 API 字段），该通道在通用门控的 audit 分支之外自行实现，漏掉了审计模式分支。任何绕过 `Check*`/`EnforceCapability` 统一判定的专用查询都存在同类风险。

## 修复方向（已落地）

- 模块 API 新增通用 `CheckCapability(api, capability, resource)`（查询式，回调安全）与 `EnforceCapability`（强制式，抛 `CapabilityError`）；`CapabilitySignalGateDenied` 删除。
- `CheckCapabilityVerdict` 统一实现：保护信号在任何授予之前短路；审计模式下所有拒绝（含保护信号）降级为一条 `vm->AuditCapability` 事件行并返回放行；非审计门控保持原语义。
- signal 模块改调 `api->CheckCapability(api, "signal", name)`，迭代回调中只记录判定、迭代结束后统一抛错（消息保留 "protected"/"--allow-signal" 字样）。

## 残留项（记录，非本票范围）

- 审计模式下保护信号被放行是按 §20.8 统一语义的决策结果（kill switch 属于"本应拒绝"的判定）；如需把保护信号定义为结构性无条件拒绝（审计也不豁免），需先修订门控章节语义再改判定顺序。

## 复现

```bash
# 修复前：审计模式下 enableSignals 直接失败，stderr 无 [CAPABILITY-AUDIT]
# 修复后：stdout 打出 ENABLED，stderr 恰有一条 {"capability":"signal",...} 事件行
output/bin/al tests/safety/test_safety_signal_audit.al
```
