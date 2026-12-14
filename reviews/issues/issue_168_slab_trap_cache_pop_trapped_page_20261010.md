# Issue #168: [gc/高] AL_SLAB_TRAP 隔离页可被 cache-pop 分发：无辜分配者写入陷阱页即 SIGBUS（trap 模式自身不可用）

- **分类**: 内存安全排查工具（mprotect 页陷阱 × 线程 cache 生命周期）
- **风险**: **高**（排查工具自身的缺陷：`AL_SLAB_TRAP=1` 下，无辜分配者在 boot 阶段或常规流量中就会遇到 SIGBUS，
  原因是陷阱页上的节点仍留在 thread cache 内被弹出分发；
  基线即可复现，不是这批修复引入的；它阻断了 #141 完成路径中的 TRAP soak（长时间浸泡式压测）手段）
- **日期**: 2026-10-10
- **状态**: resolved（2026-10-10 审计方验收通过：TRAP=1 的 trap-churn 守卫跑 2 轮全部通过，FA soak 的开发方证据已审读，trap 关闭路径的 benchmark 结果都在基线区间之内。原记录 2026-10-10：保护前存在性核验、共享 freelist 剥离、trap 模式禁用 cache 分发；FA soak 设 TRAP=1 后从刚启动就崩溃变为 15/15 轮全部通过，详见文末修复记录）

## 现场一：trap-churn 守卫（release + .env，基线二进制）

`tests/gc/test_gc_slab_trap_churn.al`（.env: `AL_SLAB_TRAP=1
AL_GC_THRESHOLD=1`）在基线二进制（这批修复之前的提交，含全部 #141 护栏）
上 8/8 刚启动即以 SIGBUS 崩溃；在干净的 release 修复树上同一条命令 6/6 PASS。
该缺陷与修复批次无关，并且依赖分配模式：轻负载语料不触发，重 churn（反复创建并丢弃对象）才触发。

## 现场二：FA pty soak boot（`AL_SLAB_TRAP=1`，基线与修复树同样崩溃）

FA soak 由 fa_pty_soak.al 驱动（已随 agent/ 资产清理删除，形态在本单留档）：FA 子进程 boot，~1.2s 内发生 9 轮 GC，
每轮释放 4-6k 个对象：

```
[CRASH] why: SIGBUS
[CRASH] fault addr: 0x0000000873a9fdc0
[CRASH] vm frame: coro=1 fn=App::RunOnce (code type=1 idx=200 pc=132)
         src=atui/app/app.al            <- InstNewObject -> GcNew<Object> 200B
[CRASH] slab ops (last): cache-pop bucket=3 node=0x0000000873a9fdc0 reqSize=176
[CRASH] slab trap: 3 page(s) currently mprotect-read-only
[CRASH] mem around fault: +0008..+0056 全为 0x5afec0debaadf00d（free-push 金丝雀原样）
[CRASH] slab busts: none recorded
```

- 弹出节点 `0x873a9fdc0` 与前一次 free-push 的同桶节点
  `0x873a9fe70` 位于同一页且相邻（bucket 3, 176B）；该页已被 mprotect 置为只读。
- 无辜的消费者（GcNew 构造时在偏移 0 处写入）触发 SIGBUS。这**不是**捕获到陈旧
  写者，而是陷阱页上的节点没有被隔离出 thread cache。
- FA 场景的崩溃形态与 2026-10-09 下游 cache-pop 现场处于同一位置
  （App::RunOnce pc=132），但那一次的根因是野链头（`[SLABPOP]` 护栏未及触发），
  这一次是陷阱页被分发。两者的根因不同，不可混为一谈。

## 根因方向

陷阱启用时（整页全空 → mprotect 只读）只隔离了 `b.freelist`（共享
freelist），各线程 cache 中指向该页的节点没有同步清除；后续 cache-pop
把这些节点当作可分配内存交给 GcNew，首次写入即 SIGBUS。修复方向：
启用陷阱时扫描各 worker 的 cache（pageMutex_ 下），剔除落在陷阱页上的节点；
或者在 cache-pop 时增加陷阱页检查（复用 pop-guard 慢路径）。

## 影响

- `AL_SLAB_TRAP=1` 当前不能用于任何真实负载（boot 阶段就崩溃）；#141 的
  「mprotect 陷阱 = 人赃并获决定性手段」在修复前不可依赖。
- 金丝雀、整链走查、`[SLABPOP]` 三条护栏不受影响：
  默认护栏组下 FA soak 15/15 全部通过。

## 复现命令

```bash
# 现场一（基线即可复现）：
AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1 output/bin/al tests/gc/test_gc_slab_trap_churn.al
# 现场二（FA 与 atui 为仓库同级 checkout 时；soak 驱动已随 agent/ 清理删除）：
AL_SOAK_FA_DIR=<FA checkout> AL_VM_WATCHDOG=off AL_SLAB_TRAP=1 \
  output/bin/al <fa_soak_driver>
```

## 修复记录（2026-10-10，lang/c/vm/gc.h）

根因补充：除了「陷阱页节点仍在 thread cache 被分发」之外，原来的 freedCount
保护判据本身并不健全。它统计的是页的累计 free 次数：分配-再释放循环会
重复累加，过早释放写者发出的重复或错误 Free 也能把它抬高，这两种来源都会
在页仍有活跃槽位时触发 mprotect。修复包含三项：

1. **保护前存在性核验**（`TrapVerifyAndProtect`）：页进入 mprotect 前
   逐一核验其全部槽位确实位于共享 freelist 或 quarantine（位图标记，
   O(shared+quarantine)，仅保护时刻执行）。只要有缺口就拒绝保护，并限流
   打印 `[SLABTRAP] page not fully accounted`。既往现场中该形态既是
   工具缺陷的证据，也是 #141 写者的证据，从此两者不再混在一起。
2. **共享 freelist 剥离**：核验通过后同步把该页节点从共享 freelist
   摘除（pageMutex_ 下重链），refill 不可能再把只读内存拼进线程 cache。
3. **trap 模式禁用 cache 分发**（`Refill`）：trap 开启时共享 freelist
   不再 splice 进线程 cache（每分配一次在 pageMutex_ 下弹出一个节点），线程
   cache 在 trap 模式下始终为空，受保护页经 cache 送达调用者的通路
   整体消失。quarantine 记录（`kQuarantineCap` 封顶）承载核验的记账记录，
   Release 时随整页回收清除。

配套：trap 模式下 Free 站点始终执行 `VerifyPtr`；对不属于本桶族或
落在错误桶上的 Free，在现场按受控方式触发崩溃。热路径（trap 关闭）只新增一个静态布尔分支：
gc_pause 103 / gc_throughput 224 / class_instantiate 494 / list_append_pop 1164，
全部处于既有基线区间之内。

**验收**：`fa_pty_soak.al` + `AL_SLAB_TRAP=1` 重放三处现场同形式的负载，
修复前 boot 阶段即 SIGBUS 崩溃，修复后 15/15 轮 PASS、exit 0；trap-churn 带 .env 6/6
PASS。看护用例：`tests/gc/test_gc_slab_trap_churn.al`（.env 驱动，
套件内常驻），加上 FA soak TRAP=1 验收与 #141 场景驱动（两驱动已随 agent/
资产清理删除，验收记录内嵌本单与 #141）。trap
模式作为诊断手段的代价：每次分配和释放各多一次 pageMutex_ 操作，Free
站点多做一次 O(pages) 核验，仅 AL_SLAB_TRAP=1 时生效。

## 现场三：FA e2e smoke 驱动进程 boot 期 SIGBUS（零 GC 轮次下的账目佐证）

下游 FreeAccess 会话（2026-10-10，基线二进制，早于 #164 修复）以
`AL_SLAB_TRAP=1` 运行 FA e2e smoke 套件，smoke 驱动进程自身在模块加载阶段
遇到 SIGBUS（不是 FA 子进程；没有发生协程切片、事件环未启动、gc rounds 环为空）：

```
[CRASH] why: SIGBUS
[CRASH] fault addr: 0x00000009bc9ed410    <- 最近一次 cache-pop 返回的节点
 op=cache-pop bucket=4 node=0x00000009bc9ed210 reqSize=200   (成功)
 op=free-push  bucket=4 node=0x00000009bc9ed310 reqSize=200   (此后本页被保护)
 op=cache-pop  bucket=4 node=0x00000009bc9ed410 reqSize=200   (GcNew 写只读页 -> SIGBUS)
[CRASH] slab trap: 1 page(s) currently mprotect-read-only
[CRASH] gc rounds: (none collected yet)
```

与现场一/二同根因（陷阱页节点仍在 thread cache 被分发），这里再补充一条记账上的约束：
trap 模式下 Free 只隔离、不复用，零 GC 轮次就没有 ReleaseTrappedPages 复位。
freedCount 要达到 slotsPerPage，需要同一个页发生 255 次 free 事件，而此刻 cache 里仍可能
残留同页节点可被弹出。在没有释放循环复位的情况下，这两个事实同时成立，只能由**Free 事件数超过槽数**
来解释（同一地址被重复 Free，或错误地址的 Free 让页计数被错误抬高）。也就是说，本现场同时
暴露了 #168 的工具缺陷和 #141 的过早释放写者（该二进制上尚未修复）。
附件：`issue_168_al_crash_20261010T033846Z_29506.log`。
