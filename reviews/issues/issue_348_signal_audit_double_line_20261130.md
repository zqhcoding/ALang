# Issue #348: [signal·低] 信号能力在 audit 模式一调用产生两条事件行

- **分类**: 治理（audit 事件契约）
- **风险**: 低（audit 流消费者按"一次违规一行"解析时计数翻倍）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。按票推荐方向：边界层对 signal 仅 enforce（Audit 判定不记行），audit 事件统一由模块内按名层记录（resource=信号名，粒度更精确）。守卫 `test_safety_signal_audit.al` 强化：单信号恰一条且 resource 为信号名；新增双信号臂恰两条各含其名；safety 全类回归绿）

## 现象

`--permission-audit` 且未 `--allow-signal` 时，`enableSignals([a,b])` 产生三行 `[CAPABILITY-AUDIT]`：边界 `GateNativeCallStr` 对 `enableSignals`/`waitSignal` 判 toggle 记一条（resource=函数名），模块内对每个信号名再 `CheckCapability` 各记一条（resource=信号名）。audit 文档承诺"一次违规一条结构化事件行"；其余能力均只记一条。

## 影响

事件流计数与告警阈值失真。

## 根因方向

边界判定与模块内按名判定是双层（后者是共享判定引擎接入时新增），audit 降级在两层各自发生。

## 修复方向

信号只在一层判定/记行：推荐边界层仅 enforce 不 audit（audit 判定交给模块内按名层，resource 更精确），或模块内 audit 判定静默（信任边界层已记）。守卫：audit 模式下 `enableSignals(["SIGHUP","SIGUSR2"])` 恰好一行/两行（按选定的 resource 粒度），enforce 行为不变（现守卫 `test_safety_signal_audit.al` 同步强化条数断言，见票 #351 G3）。
