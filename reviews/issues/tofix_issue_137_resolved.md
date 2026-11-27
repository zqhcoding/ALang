# tofix_issue_137: VM 布局敏感野写（仅 TSan 可见的野写追查）（red 方处置）

- **状态**: tofix（待审计方验收）
- **处置日期**: 2026-10-16
- **处置摘要**: 本单验收的前置条件是「Linux x86_64 TSan 会话复跑最小复现 + safepoint_pool UT」。
  本会话已在 macOS arm64 上使 TSan 全量插桩构建可用（Apple clang 21 自带 arm64 TSan
  运行时；原 CMake 门禁已过时，本地方案与注意事项记录于 `docs/agents/tsan.md`），并以
  当前树完成了单据要求的全部验证项，结果全部干净。追查期间 TSan 另行暴露并修复了
  四类真实的跨 worker 竞争（即「未定位野写」的候选写者群体），详见下文。

## TSan 验证矩阵（当前树，全量插桩，AL_GC_THRESHOLD=1）
- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §21.6（GC 引用计数/所有权规则）、§22.3（Slot/GC）。修复的四类竞争都是上述契约在实现层的缺口。

| 验证项 | 结果 |
|---|---|
| `n = 1` ×8（新进程逐次） | 全部干净（0 崩 0 race） |
| 500 轮 list/dict 分配 churn（反复创建并丢弃对象）×3 | 全部干净 |
| safepoint_pool UT 五探针（逐对象 -fsanitize=thread 编译后归档链接，不与未插桩对象混链） | 全 PASS、0 race（并行 mark 期变异 / fresh exec 返回 / RunFunctionToCompletion 双模式） |
| FA 应用冷缓存 boot | rc=0、0 race（修复前同一负载 7 warnings + SIGSEGV） |
| mn_chaos / park_registry_dedup / spawn_chain / select_churn / gc_result_waiters | 全 PASS、0 race |

## 追查期间修复的四类竞争写者（`ad1d86bc`）

单据观察到的野写（通过野指针写坏内存；offset-0 计数读出 0x52/0x56、`execCtx_` 出现坏值）
属于"多写者共享状态无同步"家族。本会话用 TSan 逐点定位并修复了四类，
均可由普通并发代码触达：

1. VM 懒填充缓存（typeNameCache_/slotTypeNameCache_/methodNameCache_/evalCache_）：
   读方在遍历桶，另一 worker 同时在插入并触发 rehash，桶数组被释放后仍在读（UAF）。
   修复：用单一 recursive mutex（`lazyCacheMutex_`）串行化。
2. 协程等待槽（coroNativeContext/wrapped）：一个 waker 在读、另一个 waker 在发布，
   恢复切片又在解包读取。修复：改为 relaxed 原子，与 state/deferredWake 采用同一约定；
   多字段更新序列仍由 parkedCorosMutex_ 串行化。
3. 容器快路径：早期 `.len` 属性读、list 切片、由容器支撑的迭代器推进，
   都在无锁读 list/dict/set 存储，同时另一 worker 的 append 触发 realloc
   （use-after-poison，下游 IntrSeq/for-in 崩溃形态，见 #187/014409Z 转储归因）。
   修复：ContainerGuard。
4. 崩溃现场记录环：recent-frees/gc-round/bust/sweep-live 记录的裸写，与 dump
   输出方的并发读。修复：relaxed 原子加缓存行对齐（环回绕造成的记录撕裂对现场
   排查可以接受，未定义行为不行）。

## 保留项（交审计方复核）

- 布局敏感性实验（把 `poolQuorumDepth_` 移回 VMExec 中部，重建崩溃发生时的数据
  布局）可在本机 TSan 构建下复跑。修复批次合入后 `n = 1`、churn、UT 全部干净；
  若审计方需要，可按 `docs/agents/tsan.md` 的流程重建当时的布局复测。
- 金丝雀与三项现场记录机制默认保持开启；下一现场（无论哪个平台）将直接给出写者栈。

## 审计方验收记录（2026-10-25，Linux x86_64 TSan 会话）

验收前置（单内「待 Linux TSan 会话复跑最小复现 + safepoint_pool UT」）全部达成：

| 项 | 结果 |
|---|---|
| `n = 1` ×8（新进程逐次，AL_GC_THRESHOLD=1） | 全部 rc=0，0 崩 0 race |
| 500 轮 list/dict/set churn ×3 | 全部 rc=0，0 race |
| safepoint_pool UT 五探针（-O1 -g -flto=auto -fsanitize=thread 逐对象编译 + 档案链接，86 TU） | 全 PASS（含 parallel(4)/single-worker(1) mark 期变异 / fresh exec 返回 / RunFunctionToCompletion 双模式），0 race |
| park_registry_dedup / spawn_chain / select_churn / gc_result_waiters（TSan 构建 ×1） | 全 rc=0，0 race |
| mn_chaos（同上） | 逻辑 PASS，另有 2 条新竞态，已另立 #208（相关代码晚于本单 macOS 矩阵：slice.cc staged-wake 重放读者由 a024375a/7a38e9fa 引入） |

环境注记：构建使用 `build.sh -T`（ENABLE_TSAN=on）；UT 归档按 run.sh 方法论以
`-flto=auto -fsanitize=thread` 逐对象编译（86 TU，281MB 归档）；FA 冷缓存 boot
项在 Linux 无法执行（FA checkout 不在那台机器），该项以 macOS 侧开发方记录
（0 warnings + rc=0）覆盖。金丝雀与三项现场记录机制默认开启的状态维持不变。
