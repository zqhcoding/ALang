# 551 — [VM GC/中] ASan 构建在多模式轮暴露的 GC 根毒化读与退出容器溢出家族

- **分类**: VM GC（ASan 敏感度暴露的既有缺陷家族；非本轮改动引入）
- **风险**: 中（ASan 构建必现中止；Release 构建不受影响，Release 套件全绿）
- **日期**: 2026-12-23
- **状态**: open（开发方 A/B 取证立案；未修复）

## 现象（全部实测，2026-12-22，macOS arm64 ASan 构建）

ASan 构建（`bash build.sh -A`）在套件模式轮下稳定暴露以下失败，改动前基线（stash 重建）
逐项复现，与 #445 修复无关：

1. `AL_GC_MODE=full`（Full-Forensics 轮）5 项中止：MarkPush 读毒化对象（use-after-poison，
   READ 1 at GcMarkRoots → ForEachRootSlot → MarkRootSink::Header → TraceObject → MarkPush）。
   GC 根槽引用了已被释放并毒化的对象，即 full 模式的根登记簿持有了死对象：
   - test_gc_refbalance_churn（3/3 复现）
   - test_gc_coro_rethrow_queue_ref（3/3 中止）
   - test_gc_mn_channel_forin_park（1/3 中止）
   - test_gc_list_method_receiver_park_churn（轮内偶发）
   - test_gc_slab_trap_churn（轮内复现）
2. `AL_CO_MN=0`（Single-Worker 轮）：test_co_shutdown_result_wedge 中止（readyQueue_ 容器
   溢出写，RunCoroUntilDone 内 swap-remove 写越当前 size 标注区；5/5 复现）。
3. `AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_GC_THRESHOLD=64`（GC Stress 轮）：
   test_gc_closure_container_churn 超时/失败（基线超时 3/3）。

Release 构建（`bash build.sh`）coroutine+gc 七轮 1522/1522 全绿；macOS 全量套件（2026-12-22，
7 轮 5751/5751）全绿。缺陷只在 ASan 的毒化/容器标注敏感度下表现，Release 为静默或无影响。

## 影响面

ASan 构建的套件轮无法作为验收门（模式轮红）；full 模式的根登记簿缺陷若同样存在于
Release，形态是标记阶段读已释放内存（静默破坏），需要排除。

## 根因方向

1. full 模式根毒化（MarkPush 家族）：根槽的登记与清除不对称——某个 root-slot 持有者
   （退出的协程帧、模块命名空间、native 持有表）在对象释放后没有从根集合移除。排查顺序：
   `AL_REFNODE_TRACE` 抓中毒化对象的首轮回收轨迹；对 GcMarkRoots 的根来源逐类核对
   （execs/frames、module namespace、native-held 表、exit handlers、注册表）在 full 模式
   释放路径上的清理时序；与 rcAudit 的持有者画像交叉。
2. wedge 容器溢出：退出排空与 ~VM 阶段 readyQueue_ 的 clear/pop 顺序竞争——某次 swap-remove
   或 push 发生在 clear 之后的标注区。需要在退出序列上加断言（clear 后 push 即 abort）定位
   调用方。
3. closure_churn 超时：stress + AL_GC_THRESHOLD=64 下的进度问题（基线即超时），先确认是
   活锁还是吞吐退化。

## 复现命令

```
cd <checkout>
bash build.sh -A
export AL_GC_MODE=full; output/bin/al tests/gc/test_gc_refbalance_churn.al   # 中止
AL_CO_MN=0 output/bin/al tests/coroutine/test_co_shutdown_result_wedge.al                          # 中止
```
