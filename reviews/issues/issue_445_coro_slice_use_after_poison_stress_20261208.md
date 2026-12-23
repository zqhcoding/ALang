# 445 — M:N stress 下 RunCoroSlice 写入 GC-poisoned 槽内存（ASan use-after-poison）

分类为 VM 并发/GC 边界（释放后写）。风险为高。2026-12-08 登记；2026-12-21 开发方对齐台账时票据与台账都没有修复记录，统一为 open；2026-12-22 开发方完成根因定位与修复（见 2026-12-22 记录），状态为 tofix（2026-12-22 开发方修复完成，待审计方验收）。

## 观测行为（实测）

`tests/coroutine/test_co_anonymous_forms.al` 在 M:N stress 环境（`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`）下偶发 ASan 中止（约 1/3～1/5 次），两次独立构建均复现：

```text
==82492==ERROR: AddressSanitizer: use-after-poison on address 0x00010d12a250 at pc 0x000102ef7e70
WRITE of size 8 at 0x00010d12a250 thread T4
    #0 0x000102ef7e6c in lang::vm::VM::RunCoroSlice(lang::vm::HeapFrame*, int)+0x1aed4 (al:arm64+0x10042fe6c)
    #1 0x00010307ddb8 in lang::vm::VM::MnWorkerLoop()+0xf0c
    #2 0x00010307c474 in lang::vm::VM::MnWorkerTrampoline(void*)+0x14

Address 0x00010d12a250 is a wild pointer inside of access range of size 0x8.
shadow: f7（Poisoned by user，GC slab 毒化标记） => f7 毒化 8 字节槽
```

测试主体已打印 `PASS co anonymous forms` 之后工作线程才触发写——故障落在测试完成后的
teardown/续跑阶段，写目标为已被 GC 毒化的 8 字节槽（影子值 f7 为收集器 quarantine 毒化）。
崩溃转储 `al_crash_20261208T072826Z_82492.log` / `al_crash_20261208T073352Z_87158.log`
（原始文件不入库，关键行已内联如上）。

## A/B 定界

pre-fix 与 post-fix 两个二进制（差一提交：融合算术指令的列表回退分支 move→copy，见
`fdac231d8`）各跑 5/3 次 stress：

```text
pre-fix:  anonymous_forms 1/5 中止（+0x1ac48，同一 RunCoroSlice 偏移带）；generator_reentry_cancel 1/3 超时
post-fix: anonymous_forms 1/3 中止（+0x1aed4）；generator_reentry_cancel 3/3 超时
```

故障率同带，判定为 pre-existing 潜伏缺陷，与本提交无因果。pc 偏移在两构建间相差
0x28c 属重编译偏移，故障形状（WRITE 8 到 GC-poisoned 槽）完全一致。

## 影响面

M:N 调度下工作线程在协程 teardown/续跑路径写已回收槽内存。ASan 构建必现中止；
release 构建为静默内存破坏（写坏相邻存活对象），与 #418 的 stress 组合 teardown
清理遗漏同环境族（M:N + stress + GC），不排除同一根因的两个面。

## 根因方向

1. 协程帧 LocalVars 槽内存的存活期与 GC quarantine 竞态：工作线程续跑一个其槽内存
   已被判死（poisoned）的帧，帧存活期记账在 M:N teardown 路径缺一环。
2. RunCoroSlice 的 do_hot 内联写回 `lhs = ...` 直写 LocalVars()[a]，而该帧可能已在
   取消/异常路径被标记回收——需要核对 teardown 与 worker 续跑之间的所有权票据。
3. 定位顺序：AL_MARK_VERIFY=1 下收集器毒化时间点 vs 帧回收时间点的时间线比对；
   AL_REFNODE_TRACE 抓该帧对象的首轮回收轨迹；对 #418 的未配对 SlotCopySlow/SlotAssignSlow
   保留集合交叉核对。

## 复现命令

```bash
cd <checkout>
AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1 output/bin/al tests/coroutine/test_co_anonymous_forms.al
# 偶发（1/3～1/5）；ASan 构建（build.sh -A）下必现中止形态
```

## 与 #418 交叉核对结论（2026-12-08）

两票同属 M:N stress + teardown 窗口家族，但缺陷签名不同，维持分立：
- #418 是**未配对保留**（SlotCopySlow/SlotAssignSlow 的销毁从不运行，对象 rc 停在 1，泄漏而非破坏）；
- 本票是**失效写入**（RunCoroSlice 对已毒化槽 WRITE 8，破坏而非泄漏）。
二者可共享同一根因面：M:N teardown/续跑窗口内槽位配对纪律缺失——同一处漏配对在保留视角即 #418 的未配对销毁缺失，在已回收槽上的迟到写入即本票。定位时先修任一侧，另一侧以同一环境复跑定界；#443（同日修复的 select 超时路径迭代器失效）证明本家族的故障点常在单一编码失误，全站点复核式排查优先于新机制设计。

## 2026-12-16 复验与假设修正（ASan Debug 构建，当前树）

当前树（含 #477/#479/#480/#476 修复）下 `test_co_anonymous_forms.al` 压力环境仍复现：fast 通道 1/3、
`AL_EXC_TRANSPORT=legacy` 1/4 中止——**与 #418 一致，快速异常通道假设同样证伪**（longjmp 跳析构不解释
本票）。写入目标的地址落在 GC slab 区（shadow f7，毒化 8 字节）：帧存储从不被 poison（唯一的
poison 调用是 slab 侧），所以写入目标是**已释放的 GC 对象或容器缓冲**（List::elements/flatAttrs/
Iterator::slots/attrs store 一类），不是发现单猜测的"帧 LocalVars 槽内存"——假设修正为：某个协程
切片经 handler 直写（如 `lhs = ...` 到容器缓冲）时持有一个引用计数已归零的容器裸指针。写入帧
`RunCoroSlice+0x1b05c` 的行级符号化被 LTO 阻断（atos 无 inline 映射），需一次关 LTO 的 ASan 构建
重抓转储后定位到具体 handler 与失效容器。

## 2026-12-22 开发方根因定位与修复记录

ASan 构建（arm64）复现后经 lldb 寄存器取证与反汇编比对定位根因：故障写入发生在
`RunCoroSlice` 的 DONE 路径 `hf->stackDepth = 0`，目标地址 = `*(执行器 currentCoro_) + 0x40`
（lldb 两次命中：`*(x19+0x940)` 与故障目标基址完全一致，+0x608 与 `onComplete` 成员吻合），
即帧本身已被 GC 释放并毒化。机制：重复队列条目（唤醒竞争跨队列入队）被另一个 worker 弹出，
看到 `CORO_DONE`（原 runner 刚在 DONE 路径开头 ForceState）走 `finishPopped` 分支调用
`FinishCoro`，其所有权 `GcUnref` 把引用计数降到 0 → 帧被释放进 quarantine 毒化 → 原 runner
继续执行 DONE 路径剩余写入时命中毒化内存。

修复（take-6）：`HeapFrame` 新增 `sliceFinishing` 旗标，DONE 转换处置位、DONE 路径结束处
清零；`FinishCoro` 入口在该窗口内让路（`mnParallel_` 门控——窗口只保护跨线程完成者，单执行
器形态在完成线程自身上完成帧，永不竞争窗口）。让路者不认领 exactly-once 门，runner 自己的
post-slice `FinishCoro` 照常完成簿记，不会搁浅。

验收证据：

- 复现循环：修复前 ASan+stress 下 1/3～1/5 必现中止；修复后 `test_co_anonymous_forms`
  12 次 + 10 次 + 8 次共 30 次复现循环零中止（`AL_CO_SCHED_STRESS=on AL_CO_MN=2
  AL_MARK_VERIFY=1`）。
- 扩展矩阵：cancel 窗口竞争、generator 重入取消、channel select 四个 stress 用例各 4 次
  ASan 循环零失败。
- 聚焦套件（Release 构建）：coroutine+gc 七轮 1522/1522 全绿，与改动前基线一致。
- 中间形态（给 runner 加完成引用守卫的方案）在单执行器形态引入回归，已整体撤销并改用
  窗口旗标方案；最终形态在 61 失败 → 0 新增回归的迭代后收敛。

### ASan 构建的既有失败面（A/B 证实与本次无关）

AL_CO_MN=0/AL_GC_MODE=full 等 ASan 模式轮在改动前基线上同样失败（stash 重建后 5/5、
3/3 复现）：`test_gc_refbalance_churn`、`test_gc_coro_rethrow_queue_ref`、
`test_gc_mn_channel_forin_park`、`test_gc_list_method_receiver_park_churn`、
`test_gc_slab_trap_churn`（MarkPush 读毒化对象，GC 根引用了已释放对象）、
`test_co_shutdown_result_wedge`（readyQueue_ 容器溢出）、`test_gc_closure_container_churn`
（stress 轮超时）。这些属于 ASan 敏感度暴露的既有缺陷家族，不阻塞 Release 门（Release 全绿），
登记为独立观察项。修复记录以 Release 套件为验收门。

状态改为 tofix：修复已落库，等待审计方验收。
