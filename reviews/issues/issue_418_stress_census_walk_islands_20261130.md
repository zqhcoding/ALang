# Issue #418: [gc·中] GC stress 组合下 walk 产出元组在金丝雀普查中被判为单成员 island（消费后仍被登记持有）

- **分类**: GC（M:N 调度 + 阈值收集 + 新生代登记的交互）
- **风险**: 中（仅 GC stress 轮环境出现；串行与常规模式全部干净；普查可见但 exit canary 的 leak 判定为 islands 而非 dangling 泄漏域外的真持有）
- **日期**: 2026-11-30
- **状态**: open（2026-12-07 审计方复探：当前树仍复现——同环境普查 leak=237 components=237 danglingRoots=128，形态一致（单成员 List island，rc=1 margin=1）；本次普查首次把 holder 归因到 **"newborn pending list (birth pin)"**，直接支持根因方向 1（跨线程消费后新生代登记判 abandoned、prune 以 birth pin 保留至 teardown）。2026-11-30，从原生持有引用生命周期修复（reviews/issues/issue_356_native_pin_leak_family_20261130.md）的验证中分离；该票的串行语义修复与功能守卫已落地）

## 现象

环境：`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64`（run.sh 的 GC Stress 轮组合），工作负载为 10 轮 `for e : fs.walk(BASE)`（6 目录树，60 个产出元组）。

- 元组创建引用的消费确实全部发生：AdvanceIterator 的 producedHandout 计数在串行与 stress 下均为 60（3 列表 × 20... 按元组计 60）；消费点为 for-in 入栈之后（`ConsumeIteratorProducedRef`）。
- 但 exit canary 普查仍报 `leak objects=178 components=178 islandMembers=178 danglingRoots=118`，全部为 `type=List class=- rc=1 margin=1` 的单成员 island（≈ 全部 walk 产出列表：60 元组 + 120 dirs/files）。
- 同负载串行 full-mode 普查为 `leak objects=0`；locals/findIter 负载在 stress 下亦为 0。
- 修复前（无消费）同环境普查为 0——但那是因为产出对象被 registry pin 永久持留（nativeHeldReachable 桶），普查对其失明；修复后消费释放了 pin，stress 组合暴露出真实交互。

## 影响

GC Stress 轮的普查口径下 walk 负载不再干净（守卫已在 stress env 下跳过该臂并以新票跟踪）；非 stress 环境无影响。

## 根因方向

怀疑点按可能性排序：
1. M:N 迁移下元组的出生线程与消费线程分离，新生代登记（thread-local batch splice）在跨线程消费后把对象判为 abandoned（prune 的 "keeps truly abandoned ones (leak until teardown)" 路径），普查按 island 呈现；
2. AL_GC_THRESHOLD=64 的高频收集与 producedHandout 的 TempRoot/消费窗口交错，prune 或 sweep 在窗口内做出保留决定；
3. 普查的 island 判定对 "rc=1 + 无边 + registry 已移除" 对象的分类把已解 pin 的正常回收中途对象计入。

## 复现

```sh
AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64 AL_GC_MODE=full AL_GC_LEAKCANARY=1 \
AL_CRASH_DUMP_DIR=<dump> <checkout>/output/bin/al <child script: 10 rounds of for-in over fs.walk of a 6-dir tree>
rg "leak objects" <dump>/alang_gc_leakcanary.log   # 178 components（守卫 test_gc_native_pinned_leaks.al 的 work 负载同型）
```

## 修复方向

1. 复核新生代登记在跨线程 GcUnref 后的 prune 行为（splice 时机、abandoned 判定）；
2. 或普查侧把 "rc=1 + nativeHeld 无残留 + spawnable slab 复用" 的对象从 island 域排除；
3. 修复后移除 test_gc_native_pinned_leaks.al census 臂的 stress env 跳过，让 GC Stress 轮直接钉住本场景。
