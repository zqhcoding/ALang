# Issue #529: [gc·中] fs.walk/scanDir 搅动滞留爬坡：约 36 对象/轮，显式 collect 不回收（#356/#418 同环境族独立签名）

- 类别：GC/原生引用生命周期
- 风险：中（长驻目录轮询服务无界增长 RSS；显式 collect 无效）
- 日期：2026-12-19
- 状态：open（审计方新立）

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
