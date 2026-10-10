# Issue #168 — [gc/高] AL_SLAB_TRAP 隔离页可被 cache-pop 分发：无辜分配者写入陷阱页即 SIGBUS（trap 模式自身不可用）

- **分类**: 内存安全取证工具（mprotect 页陷阱 × 线程 cache 生命周期）
- **风险**: **高**（取证工具自身缺陷：`AL_SLAB_TRAP=1` 下无辜分配者在
  boot/常规流量即 SIGBUS——陷阱页的节点仍在 thread cache 内被弹出分发；
  基线复现，非修复波引入；阻断 #141 闭环路径中的 TRAP soak 手段）
- **日期**: 2026-10-10
- **状态**: resolved（2026-10-10 蓝军验收通过（TRAP=1 trap-churn 守卫 ×2 轮绿 + FA soak 红方证据审读 + trap 关闭路径 benchmark 带内）。原记录 2026-10-10：保护前存在性核验 + 共享 freelist 剥离 + trap 模式禁用 cache 分发；FA soak TRAP=1 从 boot 秒崩转 15/15 全绿，详见文末修复记录）

## 现场一：trap-churn 守卫（release + .env，基线二进制）

`tests/gc/test_gc_slab_trap_churn.al`（.env: `AL_SLAB_TRAP=1
AL_GC_THRESHOLD=1`）在基线二进制（修复波之前提交，含全部 #141 护栏）
上 8/8 SIGBUS 秒崩；干净 release 修复树上同命令 6/6 PASS——缺陷与
修复波无关，且具有分配模式依赖性（轻语料不触发，重 churn 触发）。

## 现场二：FA pty soak boot（`AL_SLAB_TRAP=1`，基线与修复树同崩）

`agent/fa_refill_av/fa_pty_soak.al`（FA 子进程 boot，~1.2s 内 9 轮 GC，
freed 4-6k/轮）：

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

- 弹出节点 `0x873a9fdc0` 与其前一次 free-push 的同桶节点
  `0x873a9fe70` 同页相邻（bucket 3, 176B）；该页处于 mprotect 只读。
- 无辜消费者（GcNew 构造写偏移 0）触发 SIGBUS——**不是**捕获到陈旧
  写者，是陷阱页的节点未被隔离出 thread cache。
- FA 场景 crash 形态与 2026-10-09 下游 cache-pop 现场同位
  （App::RunOnce pc=132），但那次是野链头（`[SLABPOP]` 机制未及引爆），
  本次是陷阱页分发——两者不同根因，不可混淆。

## 根因方向

陷阱启用时（整页全空 → mprotect 只读）只隔离了 `b.freelist`（共享
freelist），**各线程 cache 中指向该页的节点未同步清除**；后续 cache-pop
把这些节点当作可分配内存交给 GcNew，首次写入即 SIGBUS。修复方向：
enable-trap 扫描各 worker cache（pageMutex_ 下）剔除命中陷阱页的节点，
或 pop-time 增加陷阱页检查（复用 pop-guard 慢路径）。

## 影响

- `AL_SLAB_TRAP=1` 当前不可用于任何真实负载（boot 级崩溃）；#141 的
  「mprotect 陷阱 = 人赃并获决定性手段」在修复前不可依赖。
- 金丝雀 / 整链走查 / `[SLABPOP]` 三护栏不受影响（FA soak 15/15 全绿
  于默认护栏组）。

## 复现命令

```bash
# 现场一（基线即可复现）：
AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1 output/bin/al tests/gc/test_gc_slab_trap_churn.al
# 现场二（FA 与 atui 为仓库同级 checkout 时）：
AL_SOAK_FA_DIR=<FA checkout> AL_VM_WATCHDOG=off AL_SLAB_TRAP=1 \
  output/bin/al agent/fa_refill_av/fa_pty_soak.al
```

## 修复记录（2026-10-10，lang/c/vm/gc.h）

根因补全：除「陷阱页节点仍在 thread cache 被分发」外，原 freedCount
保护判据本身不健全——它是对页的**累计** free 计数（分配-再释放循环会
重复累加），且可被过早释放写者的重复/错误 Free 虚增，两类来源都会在
页仍有活跃槽位时触发 mprotect。修复三件套：

1. **保护前存在性核验**（`TrapVerifyAndProtect`）：页进入 mprotect 前
   逐一核验其全部槽位确实位于共享 freelist 或 quarantine（位图标记，
   O(shared+quarantine)，仅保护时刻执行）；任何缺口即拒绝保护并限流
   打印 `[SLABTRAP] page not fully accounted`——既往现场中该形态既是
   工具缺陷证据也是 #141 写者证据，二者不再混叠。
2. **共享 freelist 剥离**：核验通过后同步把该页节点从共享 freelist
   摘除（pageMutex_ 下重链），refill 不可能再把只读内存拼进线程 cache。
3. **trap 模式禁用 cache 分发**（`Refill`）：trap 开启时共享 freelist
   不再 splice 进线程 cache（每分配一次 pageMutex_ 弹一个），线程
   cache 在 trap 模式下恒空——受保护页经 cache 送达调用者的通路
   整体消失。quarantine 记录（`kQuarantineCap` 封顶）承载核验账本，
   Release 时随整页回收清除。

配套：trap 模式下 Free 站点始终执行 `VerifyPtr`（外族/错桶 Free 在
写者现场受控引爆）。热路径（trap 关闭）仅新增静态布尔分支：gc_pause
103 / gc_throughput 224 / class_instantiate 494 / list_append_pop 1164
——全部在既有基线带内。

**验收**：`fa_pty_soak.al` + `AL_SLAB_TRAP=1`（三处现场的同型负载）
从 boot SIGBUS 转为 15/15 轮 PASS、exit 0；trap-churn 带 .env 6/6
PASS。看护用例：`tests/gc/test_gc_slab_trap_churn.al`（.env 驱动，
套件内常驻）+ `agent/fa_refill_av/fa_pty_soak.al`（TRAP=1 验收）+
`agent/fa_refill_av/fa_premature_free_scene.al`（#141 场景）。trap
模式在诊断语义下的代价：每分配/释放一次 pageMutex_ + O(pages) 的
Free 站点核验，仅 AL_SLAB_TRAP=1 时生效。

## 现场三：FA e2e smoke 驱动进程 boot 期 SIGBUS（零 GC 轮次下的账目佐证）

下游 FreeAccess 会话（2026-10-10,基线二进制,早于 #164 修复）以
`AL_SLAB_TRAP=1` 运行 FA e2e smoke 套件,smoke 驱动进程自身在模块加载期
SIGBUS（非 FA 子进程;无协程切片、事件环未启动、gc rounds 环为空）：

```
[CRASH] why: SIGBUS
[CRASH] fault addr: 0x00000009bc9ed410    <- 最近一次 cache-pop 返回的节点
 op=cache-pop bucket=4 node=0x00000009bc9ed210 reqSize=200   (成功)
 op=free-push  bucket=4 node=0x00000009bc9ed310 reqSize=200   (此后本页被保护)
 op=cache-pop  bucket=4 node=0x00000009bc9ed410 reqSize=200   (GcNew 写只读页 -> SIGBUS)
[CRASH] slab trap: 1 page(s) currently mprotect-read-only
[CRASH] gc rounds: (none collected yet)
```

与现场一/二同根（陷阱页节点仍在 thread cache 被分发）,另补一条账目约束：
trap 模式 Free 只隔离不复用,零 GC 轮次即无 ReleaseTrappedPages 复位——
freedCount 达到 slotsPerPage 要求同页 255 个 free 事件,而此刻 cache 仍残留
同页节点可被弹出。无释放循环复位时,两事实并存只能由 **Free 事件数超过槽数**
解释（同一地址重复 Free / 错误地址 Free 导致的错误页计数）——即本现场是
#168 工具缺陷 × #141 过早释放写者（该二进制上尚未修复）的联合显形。
附件：`issue_168_al_crash_20261010T033846Z_29506.log`。
