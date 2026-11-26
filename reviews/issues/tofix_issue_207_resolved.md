# tofix_issue_207 — EndSweep 排水触碰已释放槽位：延迟销毁条目与槽位复用竞争（UAP/过早自由）

- **状态**: tofix
- **登记日期**: 2026-10-26
- **关联**: #206/#202（同在 sweepGrace/延迟销毁邻域；本单独立成案：复现不依赖投机标志位
  路径，且早于今日任何改动即存在）

## 观察到的行为（实测）

`GcCollector::EndSweep` 的 deferredFrees_ 排水循环（lang/c/vm/gc.cc:886-898）在
`sweptSet` skip 与 `refcount.load` 读取处命中 **AddressSanitizer use-after-poison（UAP，
读取已毒化内存）**：

```
ERROR: AddressSanitizer: use-after-poison on address 0x00011c4c05bc
READ of size 4 at 0x00011c4c05bc thread T4
    #2 lang::vm::GcCollector::EndSweep()+0x564
    #3 lang::vm::VM::MnEnterSafepointIfRequested()::$_1::operator()() const+0x460
    #4 lang::vm::VM::MnEnterSafepointIfRequested()+0x6e4
    #5 lang::vm::VM::MnWorkerLoop()+0x5d8
```

abort 前的日志为同桶（bucket=1，96B list）连续 16 条警告：

```
[SLABTRAP] page not fully accounted, protection skipped
  (live/re-allocated slots or premature free): bucket=1 ... accounted=341/682
```

该 ASan abort 正是 2026-10-26 19:55 tide 会话中那次 SIGABRT 的真实来源
（`al_crash_20261026T115525Z_14926.log`，[ABORT] 帧 EndSweep+0x568 ←
MnEnterSafepoint::$_1 ← MnWorkerLoop）。此前它被误分类为 watchdog abort
落在受害者线程，现已更正。

## 影响

- ASan/Debug 构建：确定性 abort（`--only coroutine,gc --double` 套件中
  `tests/coroutine/test_co_safepoint_wait_point_survives.al` 3 轮内约 1/3 概率命中，
  命中轮整体失败）。
- Release 构建：同一病根表现为对**已被复用槽位**的过早自由（SLABTRAP
  premature free 警告即账目缺口），会腐蚀存活对象，与 tide/freeaccess 长会话
  的 list 型死对象报告同族。

## 根因方向

排水条目（sweep 内 rc→0 走 `gc.DeferFree(h)` 停车，gc.h:2167-2174 与
候选-pin 急死路径 gc.h:2209-2213）在 EndSweep 处理前，其槽位已被另一路径
FreeObject 并毒化/复用：

- `sweptSet` skip 只覆盖「本轮 toFree 成员」；上一轮已释放、随后再次入队的
  陈旧条目不在此集合内。
- 排水自身 `UnrefChildSlots(h)` 对同一 pending 集内的子对象先释放时，后续
  父条目的子 unref 落在已毒化内存（canary 路径可拦截部分，但 ASan user-poison
  使**任何**读都先 fault）。
- 复现形态（`buf = []` list 重绑定 + barrier 轮 + 一个 wait-point worker）
  为单写者场景仍命中 → 病根在 GC 自身账目/时序，非用户并发。

## 复现（中性化）

```bash
# 子进程（/tmp/al_wp_child.al）:
#   buf = []
#   i = 0
#   while i < 30000000 {
#       buf.append(%"item-{i}")
#       if buf.len > 5000 { buf = [] }
#       i += 1
#   }
#   <: "CHILD-DONE"
AL_CO_MAXPROCS=4 AL_VM_WATCHDOG_TIMEOUT=2 \
AL_VM_STRAGGLER_SIM_MS=9000 AL_VM_STRAGGLER_SIM_WAIT=1 \
  timeout 40 output/bin/al /tmp/al_wp_child.al
# 期望: CHILD-DONE；实际: 随机命中 use-after-poison abort（约 1/3）或
# watchdog straggler abort（约 2/3，后者为 #191 已修面之外的又一 straggler 形态）
```

stash 验证：撤销当日全部工作区改动后重建，同样命中 → 与当日 mutex/sysmon
改动无关，为预存在缺陷。

## 备注

修复方向候选：(a) 排水条目处理前经 slab 账目验证代际/所有权（需页外元数据，
槽内任何读在 ASan 下即 fault）；(b) 消除重复入队：收紧 DeferFree 与 sweep 收集
的互斥窗口（对 `kDestroyDeferredFlag` 与 toFree 做双向核对）；(c) 排水顺序
改为子先父后，规避 `UnrefChildSlots` 触碰同集条目。

## 2026-10-26 深夜进展：UAP 问题已修（646a3174），残留问题仍开放

**真因定位：全部 UAP 都在同一地址**：EndSweep 的 pendingRegistrations_ **splice 循环**
读取 `h->sweepGrace`（header+0xc）。条目对象若在本轮 drain 中已被 FreeObject
释放，槽位已毒化，flag 的读取本身就是 UAP（此前误归因为 drain 的 refcount 读）。
FreeObject 的 erase（fa2be4a）只清理活动向量，不清 splice 持有的 pre-drain 快照。

**修复（646a3174）**：splice 循环以 `MarkVerifyLooksFreed`（shadow 探针先行 +
free-site canary 次之，均不解引用）跳过已释放条目。复现子进程 8/8+3/3 无
abort；e2e_mouse 11/11 ×2；gc/coroutine 套件 207/208（唯一失败项 = 本单的挂死问题）。

**仍开放**：premature-free 的深层问题。表现为 SLABTRAP "not fully accounted"
的大量输出（bucket=1 每页约 341-570/682 未入账），以及 collect 永不结束的挂死
（"in-flight GC collect, collector is advancing" 无限 hold）。这是释放侧
记账逻辑的独立缺陷，本单继续追踪。

## 2026-10-27 下午：两方面的收尾判定

- **UAP 问题**：已修（上文 splice 探针，646a3174）。
- **账目大量缺失问题**：SLABTRAP "not fully accounted" 的大量输出是腐蚀产物，
  根因是第五族问题（native waitPoint 泄漏，15cb9637）使回收提前开始；随该修复
  消失（每轮 16+ 条 → 0）；另一会话的
  quarantine recycle（449a71ef）补齐了释放侧护栏。alang-tmp 的 4 份
  SIGSEGV/SIGBUS（closure churn（反复创建并丢弃对象）/ channel forin / send-park）
  为同一腐蚀在修复前二进制上的遗留现象，当前 master 上 3/3 复测通过，无新家族。
- **"collect 永不结束"改判**：30M 迭代 churn 在 ASan 排查构建的基线下需 ~300s
  （12M=113s / 30M≈280-300s，严格线性 ~9.3µs/迭代），此前观察到的 124 全部来自外层超时；
  sysmon 的 "collector is advancing, hold applies" 是对合法慢收集的正确等待。
  无死锁。wait_point_survives 的 churn 预算改为自适应 stress 轮（141f700a），
  三轮全绿。

**结论**：本单三方面问题全部处理完毕：UAP 已修复；账目输出归并到第五族；慢收集确认为基线行为。
