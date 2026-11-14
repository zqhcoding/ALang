# Issue #281 — [gc/mem_suite/中] exception_churn 抛出值跨模式滞留：rc/FULL 双模式 live 集线性增长至 ~96 万对象，套件 PASS 为判据短 span 盲区

- **分类**: 运行时（GC × 异常路径引用记账 × mem_suite 判据）——缺陷 + 判据盲区
- **风险**: **中**——生产 rc 模式下高容量异常 churn 场景内存慢性爬升（每次 throw/catch 泄漏 ~2.4 对象当量）；FULL 门禁对同面「下轮重裁」永不收敛；mem_suite 该 case 的 PASS 判定是短 span 跳过盲区（非真实干净）
- **日期**: 2026-11-11
- **状态**: resolved（2026-11-13 根因修复 `8393ab2b3`：TrThrow 快路径 longjmp 跳过抛出帧析构——throw 操作码的栈顶暂存副本每个抛出泄漏 1 个引用单位，被抛 GC 值全部以 rc=1/无可枚举持有者孤儿化；修复=跳转前释放暂存槽、由 Exception 持有自带副本进 transport 记录。实测：churn 探针 2000/2000 孤儿→0；mem_exception_churn rc/full 双模式末态 live 1302（基线带）、SWEEPKEEP 0 行（Ambiguous 不收敛面同根消失）。mem_suite 判据补洞（末态 live 上限）属 C16 范围另行落地；rc 记账审计工具（`gc.rcAudit()`，B13）为本次定位手段）

## 观测行为（实测，2026-11-11 本机 macOS arm64 release 构建）

`tests/gc/mem_suite/src/mem_exception_churn.al`（30 万 throw/catch + 10 万嵌套调用 throw）在
套件 env（`AL_GC_MODE=full`/`AL_GC_MODE=rc` × `AL_GC_THRESHOLD=5000` × `AL_CO_MAXPROCS=1 AL_CO_MN=1`）下：

| 模式 | round_live 轨迹（[GCSTATS] 轮末 census） | 末态 live | 峰值 RSS | 裁定 |
|---|---|---|---|---|
| rc（生产默认） | 3641 → 149104 → 305476 → 461849 → 614585 → … → 957552 | **~95.7 万** | 362MB | PASS（span 1.3s < 2s 判据跳过） |
| full（门禁） | 3641 → 138196 → 294568 → 450940 → 607312 → … → 961302 | **~96.1 万** | 448MB | PASS（同上盲区） |
| full（ASan 构建） | +~10908/轮 × 77 轮，605.2s 未跑完 | ~84 万+（增长中） | **11.1GB** | FAIL_BUDGET（预算击杀暴露） |

关键证据：

1. **双模式滞留**：workload 全部断言通过（caught=30 万、nested=10 万，returncode 0），
   但末态 live 对象 ~96 万——约等于全程创建的 ExceptionInfo + 抛出值总量
   （循环 1：10 万 str + 10 万 dict + 10 万 Payload(+items 列表)；循环 2：10 万 dict），
   即抛出值基本**全部滞留**；
2. **FULL 模式裁定不收敛**：ASan 慢跑下 stderr 出现成片
   `[SWEEPKEEP] obj=… cls=dict rc=1 kept: holder island rooted outside the mark roots`
   —— Ambiguous 岛按 #204 设计应「下轮重裁」，实测 77 轮无一收敛（rc=1 的持有者
   在 mark roots 之外，与 #268 的持有面签名同族）；
3. **判据盲区**：release 下 workload 1.28-1.29s 跑完，监控判据对 span < 2s 的
   短进程跳过 slope/leak 判定 → 恒 PASS。套件内 FAIL_LEAK（11-08 全量轮）/
   FAIL_BUDGET（ASan 慢跑）只在负载/慢构建下暴露，独立复跑"29/29 PASS"
   实为盲区 PASS 而非干净 PASS。

## A/B 定案（非近期批次引入）

HEAD `29e9586e` vs 11-08 门禁树 `b85af814`，同 env 同构建（release）单跑：

| 树 | round_live | 峰值 RSS | span |
|---|---|---|---|
| HEAD `29e9586e` | 3641→…→961302 | 448832 kB | 1.28s |
| `b85af814`（11-08 门禁） | 3641→…→953802 | 448240 kB | 1.29s |

逐点一致（±0.8%）→ 面先于 2026-11-08 门禁树存在；与审计批次（#272/#275/#277、
#278、#268 观测面、pty/module/lsp 批次）无关。

## 影响

- 生产 rc 模式：高容量异常 churn 的长驻进程内存慢性爬升（~2.4 对象/迭代当量）；
- FULL 取证门禁：Ambiguous 岛「下轮重裁」契约对该岛形态失效，滞留集每轮纯增长
  （ASan 慢跑下 600s 预算击杀、11GB RSS）；
- mem_suite 判据：exception_churn 的绿是盲区绿——#143 判据改造（live 地板）与
  短 span 跳过的组合对该 case 无覆盖，套件对该面的权威性存疑。

## 根因方向（移交红方）

1. **持有链定位**（首选）：与 #268 汇合——ASan 构建 SWEEPLIVE-SCAN /
   REFREC 逐 ref 对账点名 rc=1 持有者；嫌疑面：thrownValue_ 持久化（#2 修复
   引入的 HeapFrame 持久化槽）在 catch 闭合后未清、ExceptionInfo 释放路径的
   子节点收支、catch 变量槽位退出清理；
2. **FULL 裁定收敛**：holder-island-outside-roots 形态的 Ambiguous 重裁永不
   收敛——裁定器对「持有者本身不可达」的岛应允许降级判死（当前保守 keep 恒真）；
3. **判据补洞**：mem_suite 对短 span 高强度 case 增加「末态 live 对象数上限」
   判定（census 已在 [GCSTATS] 输出，纯判据工作，无实现风险）。

## 复现测试用例

- 现存驱动：`tests/gc/mem_suite/src/mem_exception_churn.al`（套件 env 即复现；
  判据盲区使其在 release 独立跑恒 PASS——用 ASan 构建 + 默认 600s 预算即可
  稳定暴露 FAIL_BUDGET + SWEEPKEEP 证据）；
- 本单验收守卫（红方修复后转绿）：修复后的同一 case 在 rc/full 双模式下末态
  round_live 回落至基线带（参照同套件 dict_str_leak 等 case 的 bounded 包络），
  且判据对短 span 高强度 case 的末态 live 上限判定落地。

## 复现命令

```bash
# rc 模式（生产默认）——观察 round_live 线性增长与 362MB 峰值
env AL_GC_MODE=rc AL_GC_STATS=1 AL_CO_MAXPROCS=1 AL_CO_MN=1 AL_GC_THRESHOLD=5000 \
  output/bin/al tests/gc/mem_suite/mem_monitor.al --label ec --interval 0.002 \
  --budget 240 --output /tmp/ec.json -- \
  output/bin/al tests/gc/mem_suite/src/mem_exception_churn.al
output/bin/al tests/gc/mem_suite/mem_monitor.al --recompute /tmp/ec.json

# ASan 构建（稳定暴露面）——FAIL_BUDGET + [SWEEPKEEP] 证据
bash build.sh -A && \
env AL_GC_MODE=full AL_GC_STATS=1 AL_CO_MAXPROCS=1 AL_CO_MN=1 AL_GC_THRESHOLD=5000 \
  output/bin/al tests/gc/mem_suite/mem_monitor.al --verdict-mode asan \
  --label ec --interval 0.002 --budget 600 --output /tmp/ec.json -- \
  output/bin/al tests/gc/mem_suite/src/mem_exception_churn.al
bash build.sh   # 还原 release 构建（注意：-i 不会翻转 ASan 开关，须全量构建）
```

## 定位与修复（2026-11-13，rc 记账审计工具 B13）

### 定位路径

1. `gc.rcAudit()`（universal rc bookkeeping audit）对 exception churn 探针（2000 次
   `throw Payload(i)/catch`）一次性点名：**audited=2001, unaccounted=2000**——每个被抛
   Payload 以 rc=1、expected=0、零 holder（全堆反查边/根命中/temp/candidate/newborn/
   deferred-temp 注册表全空）孤儿化；最后一个 Payload rc=5/expected=4 恰好多 1。
2. 形态判定：单位不在任何可枚举面 → 来自**已析构对象**或**被跳过的析构**。检查
   TrThrow 快路径：`longjmp` 直达 dispatch landing pad，**跳过抛出帧全部 C++ 析构**；
   `InstThrow` 的 `auto thrown = CurrentStack().Back()` 栈顶副本恰在跳转点存活——
   每次抛出泄漏 1 个单位。
3. 交叉验证：`Exception` 临时对象经 `std::move(ex)` 转移后为空槽（Slot 可移动），
   longjmp 跳过其析构无泄漏；全仓 TrThrow 调用点排查仅此一处携带 GC 值的局部量。

### 修复（`8393ab2b3`）

`InstThrow`（lang/c/vm/core/ops/control.cc）：栈顶值 move 出栈后、调用 TrThrow 前
显式释放暂存槽（`thrown = Slot()`）；`Exception` 持有自带副本由 TrThrow move-assign
进 transportedException_（根走查已覆盖）。

### 修复后实测

| 项 | 修复前 | 修复后 |
|---|---|---|
| churn 探针 rcAudit 孤儿 | 2000/2000 | 0 |
| mem_exception_churn rc 末态 live | ~957,552 | **1302** |
| mem_exception_churn full 末态 live | ~961,302 | **1302** |
| full 模式 [SWEEPKEEP]（77 轮不收敛） | 持续 | **0 行** |

Ambiguous verdict 不收敛面同根消失：verdict 的持有面就是本修复点名的泄漏单位。
