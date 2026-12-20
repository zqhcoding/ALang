# Issue #529: [gc·中] fs.walk/scanDir 搅动滞留爬坡：约 36 对象/轮，显式 collect 不回收（#356/#418 同环境族独立签名）

- 类别：GC/原生引用生命周期
- 风险：中（长驻目录轮询服务无界增长 RSS；显式 collect 无效）
- 日期：2026-12-19
- 状态：open（审计方新立；2026-12-20 开发方部分推进：三个诱因修复已落地——newborn
  触发按未决量计（原 TLS 批深度触发在原生搅动下从不触发）、解释派发节奏补安全点到达
  （原长脚本 mid-slice 从不到达，自动轮整脚本饿死）、drain 轮管线按定点收敛（每轮推进
  一环改为整链收敛）；实测爬坡 36/轮 → 约 12/轮，小树形状全排空。剩余归因（约 12/轮的
  真实持有链、显式 collect 的定点收敛与 grace/verdict 记账的相交面）继续 open，见
  文末"2026-12-20 开发方进展"节）

## 现象（实测，macOS arm64 release，串行默认模式）

```al
function Rounds(n) {
    i = 0
    while i < n { for e : fs.walk(root) { _ = e }; i += 1 }
}
Rounds(10); l10 = gc.stats()["live"]
Rounds(400); gc.collect("full"); l1000 = gc.stats()["live"]
```

实测：`live after 10 rounds: 420  after 1000 rounds: 36089`——约 36 对象/轮爬坡（scanDir ≈ 28/轮同族；debug.locals/listDir ≈ 4；findIter 干净）。

- 显式 `gc.collect("full")` 不能回收（100 轮后 4284→4313 稳定）；一次 VM 侧分配压力（2 万个小 list）后排空至 92。
- 退出普查（AL_GC_LEAKCANARY）`leak=0 components=0 danglingRoots=0`——退出时全部回收，属运行期滞留而非退出泄漏。
- 与 #418（stress 环境单成员 island）签名不同；与 #356 声明（"逐个产出 pin 泄漏关闭"）冲突的部分：退出普查口径成立，运行期滞留未闭。

## 复现测试用例

`tests/gc/test_gc_walk_churn_retention.al`（守卫已写入仓库，当前 RED：400 轮 walk 搅动 live 增长 3988）。

## SPEC 引用

§17（GC 可观测性契约：live 数与真实滞留一致；collect("full") 的回收承诺）。

## 源码证据

walk/scanDir 产出元组的 pin 归还路径（`modules/fs/fs_adapter.cc` walk）与 newborn pending list（birth pin）的 prune 时机：滞留单位在无其它分配压力时不被任何轮次处理（PruneNewborns 依赖 drain-only round 的触发，而 walk 搅动自身不推动触发量——#488 的 upvalue 计入修复未覆盖此形状）。

## 影响

目录监控/索引服务按固定节奏 walk 将线性增长 RSS；显式 collect 无法止损。

## 修复方向

walk/scanDir/locals 产出的 pin 计入 GC 触发记账（对齐 #488 的 upvalue 处理），或把 birth-pin prune 改为不依赖阈值触发的周期动作；守卫按 live 口径钉住。

## 2026-12-20 开发方进展（部分推进，守卫仍红）

三个诱因修复落地（macOS arm64 release 实测）：

1. **newborn 触发按未决量计**（`gc_newborn.cc` `RegisterNewborn`）：原触发以 TLS 批
   深度为准，而安全点到达会splice批——原生搅动形状（walk 条目构建全部在模块 API 守护
   区内分配）的批永远到不了 4096，触发从不点火。改为按 `newbornPending_` 未决量触发，
   调度器 pacing 限频不变。
2. **解释派发节奏补安全点到达**（`slice.cc` 派发 cadence）：主协程长脚本的派发 cadence
   此前不含 `MnEnterSafepointIfRequested`，到达只发生在 slice 边界——生产预算未触发的
   搅动循环整脚本从不到达，已挂起的屏障请求整脚本不被消费（实测 400 轮 walk 0 轮自动
   回收；修复后 5+ 轮）。每窗口一次 relaxed load，无请求时零成本。
3. **drain 轮管线定点收敛**（`gc.cc` `DrainOnlyRound` + 抽出的
   `GcCollector::DrainPipelinesToFixpoint`）：drain 轮此前每轮只推进一环，积压深度乘
   上级联深度；收敛后整链在当轮排空。显式 collect 的同款收敛**有意未做**：与 full sweep
   的 grace/verdict 记账相交（grace 锁步预pass/stamp 机制）时多轮次排空触发跨条目
   unref 死对象 bust（`test_gc_finalize_method_revive` 实测复现，收敛撤回后恢复绿）。

实测：守卫 growth 3988-14429（修复前波动）→ 约 4700-6200（约 12/轮，原 36/轮）；
单目录树形状全排空（增长转负）；rcAudit 记账 0 未账。

剩余归因（继续 open）：

- 约 12/轮的真实持有链：rcAudit 全部可账（unaccounted=0，持有面 "slot of List"），
  但诊断可达性普查判不可达——两条走查（rcAudit 记账面 vs DiagRound 可达面）对某个
  持有面（嫌疑：native-held 注册表或 temp-root 面）口径不一致，需一次对照取证会话
  收口持有面身份。
- 显式 collect 的定点收敛：需要先解决与 grace/verdict 记账的相交面（grace 锁步
  预pass 的 stamp 在多轮次排空下被跨条目 unref 击穿），或裁定 collect("full") 在
  rc 模式进程中的契约口径（当前一 collect 推进一环）。
