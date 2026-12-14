# Issue #281: [gc/mem_suite/中] exception_churn 的抛出值在两种模式下都不回收：rc/FULL 双模式 live 集线性增长至 ~96 万对象，套件的 PASS 是判据在短 span 上的盲区

- 分类: 运行时（GC 与异常路径的引用记账、mem_suite 判据）：一个缺陷加一个判据盲区
- 风险: 中。生产 rc 模式下，高频异常 churn（反复抛出并丢弃异常对象）会让内存慢性爬升，每次 throw/catch 泄漏约 2.4 个对象当量。FULL 验证遇到同一问题时等「下轮重裁」，而重裁永不收敛。mem_suite 这个 case 的 PASS 判定因为 span 太短被跳过，属于盲区，不是真的干净。
- 日期: 2026-11-11
- 状态: resolved。2026-11-13 根因修复 `8393ab2b3`：TrThrow 快路径的 longjmp 跳过了抛出帧的析构。throw 操作码留在栈顶的暂存副本每次抛出泄漏 1 个引用单位，被抛出的 GC 值全部以 rc=1、没有可枚举持有者的形式被孤立。修复方式是跳转前释放暂存槽，由 Exception 持有自带的副本进入 transport 记录。实测：churn 探针的 2000/2000 个孤儿降为 0；mem_exception_churn 在 rc/full 双模式下末态 live 为 1302（基线区间），[SWEEPKEEP] 输出 0 行（Ambiguous 不收敛的同类现象随根因一起消失）。mem_suite 判据补洞（末态 live 上限）属于 C16 范围，另行实现；rc 记账审计工具（`gc.rcAudit()`，B13）是本次的定位手段。

## 观测行为（实测，2026-11-11 本机 macOS arm64 release 构建）

`tests/gc/mem_suite/src/mem_exception_churn.al`（30 万 throw/catch + 10 万嵌套调用 throw）在
套件 env（`AL_GC_MODE=full`/`AL_GC_MODE=rc` × `AL_GC_THRESHOLD=5000` × `AL_CO_MAXPROCS=1 AL_CO_MN=1`）下：

| 模式 | round_live 轨迹（[GCSTATS] 轮末 census） | 末态 live | 峰值 RSS | 裁定 |
|---|---|---|---|---|
| rc（生产默认） | 3641 → 149104 → 305476 → 461849 → 614585 → … → 957552 | ~95.7 万 | 362MB | PASS（span 1.3s < 2s，判据跳过） |
| full（验证） | 3641 → 138196 → 294568 → 450940 → 607312 → … → 961302 | ~96.1 万 | 448MB | PASS（同样是盲区） |
| full（ASan 构建） | +~10908/轮 × 77 轮，605.2s 未跑完 | ~84 万+（仍在增长） | 11.1GB | FAIL_BUDGET（超出预算被终止后暴露） |

关键证据：

1. 两种模式下对象都不回收：workload 的全部断言通过（caught=30 万、nested=10 万，returncode 0），
   但末态 live 对象约 96 万，大致等于全程创建的 ExceptionInfo 与抛出值总量
   （循环 1：10 万 str + 10 万 dict + 10 万 Payload(+items 列表)；循环 2：10 万 dict）。
   也就是说抛出值几乎没有被回收；
2. FULL 模式的裁定不收敛：ASan 慢跑时 stderr 出现成片
   `[SWEEPKEEP] obj=… cls=dict rc=1 kept: holder island rooted outside the mark roots`
   —— 按 #204 的设计，判定为 Ambiguous 的对象环（island）应当「下轮重裁」，实测 77 轮
   没有一次收敛。持有者以 rc=1 存在，位于 mark roots 之外，与 #268 记录的持有者情况
   属于同一类；
3. 判据盲区：release 构建下 workload 1.28-1.29s 跑完，监控判据对 span 小于 2s 的
   短进程跳过 slope/leak 判定，结果总是 PASS。套件内的 FAIL_LEAK（11-08 全量轮）
   和 FAIL_BUDGET（ASan 慢跑）只在负载重或构建慢时才暴露。独立复跑得到的"29/29 PASS"
   是盲区里的 PASS，不是干净通过。

## A/B 对照定论（不是近期批次引入的）

HEAD `29e9586e` 与 11-08 验证树 `b85af814`，相同 env、相同构建（release）单跑：

| 树 | round_live | 峰值 RSS | span |
|---|---|---|---|
| HEAD `29e9586e` | 3641→…→961302 | 448832 kB | 1.28s |
| `b85af814`（11-08 验证） | 3641→…→953802 | 448240 kB | 1.29s |

逐点一致（±0.8%），说明这个问题先于 2026-11-08 的验证树就已存在；与审计批次
（#272/#275/#277、#278、#268 的观测记录、pty/module/lsp 批次）无关。

## 影响

- 生产 rc 模式：异常 churn 高的长驻进程内存慢性爬升（约 2.4 个对象/迭代当量）；
- FULL 模式的排查验证：Ambiguous 对象环「下轮重裁」的契约对这种环形态失效，未回收
  对象集合每轮纯增长（ASan 慢跑下 600s 超出预算被终止，RSS 达 11GB）；
- mem_suite 判据：exception_churn 的通过是盲区里的通过。#143 判据改造（live 下限）与
  短 span 跳过的组合对这个 case 没有覆盖，套件在这一项上的结论可信度存疑。

## 根因方向（移交开发方）

1. 定位持有链（首选）：与 #268 汇合，用 ASan 构建的 SWEEPLIVE-SCAN /
   REFREC 逐个 ref 核对，找出 rc=1 的持有者。嫌疑位置：thrownValue_ 的持久化（#2 修复
   引入的 HeapFrame 持久化槽）在 catch 闭合后没有清空、ExceptionInfo 释放路径的
   子节点收支、catch 变量槽位的退出清理；
2. FULL 模式裁定收敛：holder-island-outside-roots 形态的 Ambiguous 重裁永远不
   收敛。裁定器对「持有者本身不可达」的对象环应当允许降级判死（当前的保守 keep 始终成立）；
3. 判据补洞：mem_suite 对短 span 高强度 case 增加「末态 live 对象数上限」
   判定（census 已经在 [GCSTATS] 输出里，属于纯判据工作，没有实现风险）。

## 复现测试用例

- 现存驱动：`tests/gc/mem_suite/src/mem_exception_churn.al`（套件 env 即复现；
  判据盲区使它在 release 独立运行时总是 PASS——用 ASan 构建加默认 600s 预算就能
  稳定暴露 FAIL_BUDGET 和 [SWEEPKEEP] 证据）；
- 本单验收守卫（开发方修复后转绿）：修复后的同一 case 在 rc/full 双模式下末态
  round_live 回落到基线区间（参照同套件 dict_str_leak 等 case 的 bounded 包络），
  并且判据对短 span 高强度 case 的末态 live 上限判定完成实现。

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
   `throw Payload(i)/catch`）一次运行就给出结论：audited=2001, unaccounted=2000。
   每个被抛出的 Payload 都以 rc=1、expected=0、零 holder 的状态被孤立（全堆反查边、
   根命中、temp、candidate、newborn、deferred-temp 注册表全部为空）。
   最后一个 Payload 是 rc=5/expected=4，正好多出 1。
2. 形态判定：泄漏单位不在任何可枚举的位置，说明它来自已析构的对象，或者来自被跳过的
   析构。检查 TrThrow 快路径：`longjmp` 直达 dispatch landing pad，跳过了抛出帧的全部
   C++ 析构。`InstThrow` 里 `auto thrown = CurrentStack().Back()` 取到的栈顶副本正好在
   跳转点存活，于是每次抛出泄漏 1 个单位。
3. 交叉验证：`Exception` 临时对象经 `std::move(ex)` 转移后是空槽（Slot 可移动），
   longjmp 跳过它的析构不会泄漏。全仓 TrThrow 调用点排查下来，只有这一处的局部量
   携带 GC 值。

### 修复（`8393ab2b3`）

`InstThrow`（lang/c/vm/core/ops/control.cc）：栈顶值 move 出栈之后、调用 TrThrow 之前
显式释放暂存槽（`thrown = Slot()`）。`Exception` 持有的自带副本由 TrThrow move-assign
写入 transportedException_（根走查已覆盖）。

### 修复后实测

| 项 | 修复前 | 修复后 |
|---|---|---|
| churn 探针 rcAudit 孤儿 | 2000/2000 | 0 |
| mem_exception_churn rc 末态 live | ~957,552 | 1302 |
| mem_exception_churn full 末态 live | ~961,302 | 1302 |
| full 模式 [SWEEPKEEP]（77 轮不收敛） | 持续 | 0 行 |

Ambiguous verdict 不收敛的现象与本次泄漏同源：verdict 看到的持有者正是本次定位到的
泄漏单位。
