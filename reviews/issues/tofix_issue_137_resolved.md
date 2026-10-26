# tofix_issue_137 — VM 布局敏感野写（TSan-only 野写追猎）（red 方处置）

- **状态**: tofix（待蓝军验收）
- **处置日期**: 2026-10-16
- **处置摘要**: 单据的验收前置是「Linux x86_64 TSan 会话复跑最小复现 + safepoint_pool UT」。
  本会话在 macOS arm64 上打通了 TSan 全量插桩路径（Apple clang 21 自带 arm64 TSan
  运行时；原 CMake 门禁过时，本地方案与坑位记录于 `docs/agents/tsan.md`），并以
  当前树完成了单据要求的全部验证项——全部干净。追猎期间 TSan 另行暴露并修复了
  四类真实跨 worker 竞争（即「未定位野写」的候选写者族群），详见下文。

## TSan 验证矩阵（当前树，全量插桩，AL_GC_THRESHOLD=1）
- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §21.6（GC 引用计数/所有权规则）、§22.3（Slot/GC）——修复的四类竞争均为上述契约的实现缺口。

| 验证项 | 结果 |
|---|---|
| `n = 1` ×8（新进程逐次） | 全部干净（0 崩 0 race） |
| 500 轮 list/dict 分配 churn ×3 | 全部干净 |
| safepoint_pool UT 五探针（逐对象编译 -fsanitize=thread 档案链接，非混链） | 全 PASS、0 race（并行 mark 期变异 / fresh exec 返回 / RunFunctionToCompletion 双模式） |
| FA 应用冷缓存 boot | rc=0、0 race（修复前同负载 7 warnings + SIGSEGV） |
| mn_chaos / park_registry_dedup / spawn_chain / select_churn / gc_result_waiters | 全 PASS、0 race |

## 追猎期内修复的写者族群（`ad1d86bc`）

单据观察的野写（offset-0 计数读出 0x52/0x56、`execCtx_` 坏值）属"多写者共享状态无
同步"家族；本会话 TSan 逐点定位并修复四类，均可由普通并发代码触达：

1. VM 懒填充缓存（typeNameCache_/slotTypeNameCache_/methodNameCache_/evalCache_）：
   读方桶遍历 vs 另一 worker 插入 rehash——桶数组被释放后读（UAF）。
   修复：单一 recursive mutex（`lazyCacheMutex_`）串行化。
2. 协程等待槽（coroNativeContext/wrapped）：一个 waker 的读 vs 另一 waker 的发布
   vs 恢复切片的解包读。修复：relaxed 原子（与 state/deferredWake 同款约定），
   多字段舞蹈仍由 parkedCorosMutex_ 串行化。
3. 容器快路径：早期 `.len` 属性读、list 切片、容器背书迭代器推进在无锁读
   list/dict/set 存储的同时另一 worker append 触发 realloc（use-after-poison——
   下游 IntrSeq/for-in 崩溃形态，见 #187/014409Z 转储归因）。修复：ContainerGuard。
4. 崩溃取证环：recent-frees/gc-round/bust/sweep-live 记录的裸写 vs dump 发射方
   并发读。修复：relaxed 原子 + 缓存行对齐（回绕撕裂对取证可接受，UB 不可）。

## 保留项（交蓝军复核）

- 布局敏感性实验（把 `poolQuorumDepth_` 移回 VMExec 中部重建崩溃时代布局）可在
  本机 TSan 构建下复跑——修复批次后 `n = 1`、churn、UT 全部干净，若蓝军需要可
  按 `docs/agents/tsan.md` 的流程重建时代布局复测。
- 金丝雀/取证三件套默认在线；下一现场（无论平台）将直接给出写者栈。

## 蓝军验收记录（2026-10-25，Linux x86_64 TSan 会话）

验收前置（单内「待 Linux TSan 会话复跑最小复现 + safepoint_pool UT」）全部达成：

| 项 | 结果 |
|---|---|
| `n = 1` ×8（新进程逐次，AL_GC_THRESHOLD=1） | 全部 rc=0，0 崩 0 race |
| 500 轮 list/dict/set churn ×3 | 全部 rc=0，0 race |
| safepoint_pool UT 五探针（-O1 -g -flto=auto -fsanitize=thread 逐对象编译 + 档案链接，86 TU） | 全 PASS（含 parallel(4)/single-worker(1) mark 期变异 / fresh exec 返回 / RunFunctionToCompletion 双模式），0 race |
| park_registry_dedup / spawn_chain / select_churn / gc_result_waiters（TSan 构建 ×1） | 全 rc=0，0 race |
| mn_chaos（同上） | 逻辑 PASS，**2 条新竞态 → 另立 #208**（代码晚于本单 macOS 矩阵：slice.cc staged-wake 重放读者 a024375a/7a38e9fa 引入） |

环境注记：构建经 `build.sh -T`（ENABLE_TSAN=on）；UT 归档按 run.sh 方法论以
`-flto=auto -fsanitize=thread` 逐对象编译（86 TU，281MB 档案）；FA 冷缓存 boot
项在 Linux 不可执行（FA checkout 不在该机）——以 macOS 侧红方记录（0 warnings
+ rc=0）覆盖该项。金丝雀/取证三件套默认在线维持。
