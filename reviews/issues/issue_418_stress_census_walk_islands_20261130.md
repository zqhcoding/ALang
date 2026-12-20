# Issue #418: [gc·中] GC stress 组合下 walk 产出元组在金丝雀普查中被判为单成员 island（消费后仍被登记持有）

- **分类**: GC（M:N 调度 + 阈值收集 + 新生代登记的交互）
- **风险**: 中（仅 GC stress 轮环境出现；串行与常规模式全部干净；普查可见但 exit canary 的 leak 判定为 islands 而非 dangling 泄漏域外的真持有）
- **日期**: 2026-11-30
- **状态**: open（2026-12-08 审计方深查：根因面定界到 **M:N stress 下未配对的 Slot 拷贝/赋值保留 + teardown 清理遗漏**，引用操作级证据入内；三张既有修复方向逐一证伪/证实。2026-12-07 审计方复探：当前树仍复现——同环境普查 leak=237 components=237 danglingRoots=128，形态一致（单成员 List island，rc=1 margin=1）；普查首次把 holder 归因到 "newborn pending list (birth pin)"。2026-11-30，从原生持有引用生命周期修复（reviews/issues/issue_356_native_pin_leak_family_20261130.md）的验证中分离；该票的串行语义修复与功能守卫已落地）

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

## 2026-12-08 引用操作级定界（AL_REFNODE_TRACE 证据）

复现梯度（6 目录树、`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64`、rc 与 full 模式同数）：单轮 0 泄漏；2 轮→5、3 轮→20、5 轮→50、10 轮→125（均为单成员 island，混合 List rc=1 margin=1 与 String rc=1 margin=0）。

对泄漏 tuple 对象（className="list"）的逐引用操作序列（R/U 为 GcRef/GcUnref，ra 已符号化，slot 为持有 Slot 的地址）：

1. 出生 rc=1（birth pin）→ 首引用转换（`Slot::MakeObject ← ConvertLangSlotToVmSlot` 的 R 1→2 + `GcHookNewbornFirstRef → ReleaseNewbornPin` 的 U 2→1，净 rc=1，flag 清）——handout pin 消费正常；
2. 循环期内多次 `SlotCopySlow`（栈槽 0x16da…）与 `SlotAssignSlow`（堆槽 0x619…/0x10d…/0x61d…）保留，多数成对销毁；
3. **存在未配对保留**：一个栈槽 SlotCopySlow（0x16da5fd90）与一个堆槽 SlotAssignSlow（0x10d19fdb8）的销毁从未运行——对象停在 rc=1，无任何被追踪的持有面（普查 margin=1 dangling）；
4. "done" 输出之后（teardown 期）仍有 R/U 活动于该对象——EmergencyReleaseAll 的 frameStack_ 清理路径在跑，但漏掉上述两个槽的单元。

逐一裁决既有方向：方向 1（prune abandoned 判定）**证伪**——普查 abandonedNewborns=0、birthPinned=0，prune 从未把任何对象判 abandoned；方向 2（普查排除）不采纳——对象确有真实泄漏单元，排除会掩盖缺陷；handout/延迟数据释放管线均健康（nativeHeld=0、DRDBG ghost=0）。"newborn pending list (birth pin)" 的 holder 归因是噪声：MnShutdownWorkers join 后 worker 的 TLS NewbornBatch 析构 flush 晚于最后一次 prune，条目未分类即被普查按 NewbornRegistryContains 命中。

**下一步**：追 SlotCopySlow/SlotAssignSlow 未配对点的归属——嫌疑集中在 M:N park/恢复的保存槽（savedVars/park 快照）与 EmergencyReleaseAll 的 frameStack_ Clear 是否对全部槽形态释放（`f.slots.Clear()` 是否走 GcUnref）；修复后 census 应在 stress 环境转零，方向 3 的守卫解除随之落地。`--jit=disable` 同样泄漏（5/5/4），JIT 排除。

## 与 #445 交叉核对结论（2026-12-08）

两票同属 M:N stress + teardown 窗口家族但签名不同（本票=未配对保留/泄漏，#445=已毒化槽失效写入/破坏），维持分立、协同定位：同一处槽位配对纪律缺失可同时表现为保留视角的未配对销毁缺失与本票形态、与已回收槽上的迟到写入（#445 形态）。修复任一侧后以同一 stress 环境复跑另一侧负载定界；#443 同日修复（select 超时路径 erase 后迭代器读，单点编码失误）提示本家族优先做全站点复核而非新机制。

## 2026-12-16 复验与快速异常通道假设证伪

当前树（含 #477/#479/#480/#476 修复）ASan Debug 构建、6 目录树 × 4 文件、10 轮 for-in over fs.walk、
`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64 AL_GC_MODE=full AL_GC_LEAKCANARY=1`：
`leak objects=440 components=440 islandMembers=440 danglingRoots=140`，两次运行同数（形状与 12-08 一致，
规模随树放大）。曾怀疑 VM 的 setjmp/longjmp 快速异常通道跳过被跨越栈帧的 Slot 局部析构（落点只结算
锁账本与 JIT 深度）——A/B 证伪：`AL_EXC_TRANSPORT=legacy`（全部 throw 走 C++ 展开、RAII 完整）与默认
fast 通道的普查结果逐字段相同，泄漏与异常通道无关。

## 2026-12-16 引用轨迹与延迟释放管线对账（ASan Debug 构建）

`AL_REFNODE_TRACE=List` 下取普查 danglingRoots 样本（`h=0x10d98e590`，List rc=1 margin=1）的完整
引用历史：**全生命周期只有一次 op=R（rc 0→1，符号化为 `GcRef ← Object::SetDataChild ← Object::SetListData`，
slot=0x0），此后无任何 U**。即泄漏单元就是父元组 Object 挂载子 List 的那根 pin，父对象死亡时没有
为它走任何释放路径。`AL_GC_STATS=sweep`（DRDBG 排水管线观测）同负载两种 GC 模式一致：
`totals queued=70 ... pendingNow=70`，skipPinned=0、skipPending=0、ghost=0、stale=0——排水本身
无丢弃、无 ghost 票、无 pinned 跳过，但**全负载只有 70 个条目进过队列**（walk 每轮产出 ~31 个元组、
10 轮 ~310 个父 Object 死亡，远多于 70），且最后一次 workload 期排水时 70 个条目仍在待排（release
发生在最终 flush/census 前的收尾排水）。结论收敛为：**多数元组 Object 的死亡路径既没走
SetDataChild detach 排队、也没走 UnrefChildSlots 排队，其子 List 的挂载 pin 被直接丢弃**——
与 #442 的"死容器不释放子引用"同族。下一步：定位元组 Object（fs.walk 迭代器产出、for-in 消费）
的实际死亡路径（rc 路径 UnrefChildSlots / sweep toFree ClearChildSlots / 其他绕行 free），在缺失
的路径上补子释放或孤儿入队；修复后普查应在压力环境转零，`tests/gc/test_gc_native_pinned_leaks.al`
census 臂的 stress env 跳过随之解除。

## 2026-12-20 开发方进展（同族三诱因修复落地，普查面继续 open）

同族（fs.walk 元组的原生持有生命周期）三处诱因修复随 #529 批次落地（见
`issue_529_walk_churn_retention_ramp_20261219.md` 的 2026-12-20 进展节）：

1. newborn 触发按未决量计（原 TLS 批深度触发在原生搅动下从不点火）；
2. 解释派发节奏补安全点到达（长脚本 mid-slice 从不到达，自动轮整脚本饿死——
   stress 组合下 M:N 轮的到达面不受此影响，但单 worker 复验轮受益）；
3. drain 轮管线定点收敛（每轮一环改为整链收敛）。

对本单的影响面：stress 组合下的 census 漏计（walk 元组单成员 island）与运行期滞留
共享"fs.walk 元组实际死亡路径缺失"这一根因（2026-12-16 结论：多数元组 Object 不经
SetDataChild 分离队列/UnrefChildSlots 队列死亡，子 List 挂载 pin 落空）。三处修复
改善的是轮次驱动的排空面；死亡路径本身的归因（需要 REFREC 会话定位元组 Object 的
实际析构分支）继续 open。守卫普查臂的 stress 跳过在本单闭合时一并移除。
