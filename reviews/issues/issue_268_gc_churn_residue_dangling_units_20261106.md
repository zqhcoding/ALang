# Issue #268: [vm/内存未回收驻留·中] 容器大容量 churn（反复创建并丢弃对象）后少量字符串/元素对象 rc>0 却不可达：rc 与 cycle 双模式同样驻留，full 完整扫描后即回收（持有者位于全部被追踪的 GC 根之外）

- **分类**: 运行时（GC × 引用记账）——未回收驻留问题（非内存安全问题；rc 计数多出的单位永不归还，对象被永久占用）
- **风险**: **中**（长驻进程中内存慢性爬升；正确性无影响；cycle 模式同样存在，说明不是进程默认模式翻转引入的，在 cycle 模式下早已存在；速率约为 churn 总量的 ~5%）
- **日期**: 2026-11-06
- **状态**: **resolved（2026-11-25 最后一轮全面核查：记账记录核对后零悬空，残留现象被证伪，结论是观测盲区已补齐；详见文末核查记录）**
- **关联**: rc 默认模式翻转后的 VM 机制守护测试（`tests/gc/test_gc_vm_mechanics_rc.al`，该测试证伪了机制层面的泄漏，从而把本组缺陷的范围隔离到纯容器 churn）；只涉及 drain 的回收修复（与本组缺陷无关的独立问题，闭包捕获图 rc 泄漏，已先行修复）

## 观测行为（实测，macOS arm64 release 构建）

纯容器 churn（每轮 60 次，每次构造 3000 键 dict + 3000 元素 list，共 4 轮，之后留一段清空排队的窗口期）：

```
AL_GC_MODE=rc    live 谷值滞留 ~72k（str=72,527，SLABTREND b1 alloc-free 差值同量级）
AL_GC_MODE=cycle live 谷值滞留同量级（环收集器 island 恒 0，不回收）
AL_GC_MODE=full  live 谷值回落到基线带（26.9k~51k 震荡，无趋势）
```

也就是说：full 完整扫描将其判死，说明对象确实不可达；而 rc>0，说明引用计数上多出
一个永不归还的单位。rc/cycle 两模式表现一致，排除了"模式翻转引入"；island=0 排除了
用户环；REFBALANCE（AL_MEM_DEBUG=1 的全量记账核对）没有实质性失衡（17 个热节点、
增量很小，属于地址复用带来的干扰）。

## 受害对象排查（AL_GC_MODE=full + AL_SWEEPLIVE_SCAN=1）

```
[SWEEPLIVE] obj=0x... type=1 cls=List count=1
[SWEEPLIVE-SCAN] level=0 node=0x... (List, path=victim)
    EXTERNAL: no GC-object holder - the reference lives in C++ memory
    outside every traced surface
[CRASH] victim node-op summary: refOps=1 lastRef caller=VM::InstIncLocal+0x2ec
    / vector<Slot, SlabAlloc<Slot>>::__assign_with_size+0x2c8 | unrefOps=0
```

- 受害者类型集中在 List（及字符串值），`refOps=1 / unrefOps=0`：对象出生后被某个 C++ 站点
  引用一次，该引用单位永不归还。
- 扫描给出的裁决是"在所有被追踪的 GC 根之外"：`gc_root_walk.h` 枚举的全部 C++ 根结构、
  执行帧栈、slab 中均无持有者；malloc 区的命中形似帧槽/操作数栈数组。
- lastRef 站点指向操作数栈（SlabAlloc'd `vector<Slot>`）在 `InstIncLocal` 内的增长拷贝。

## 与已修复的闭包 upvalue 泄漏的区分

`38788633` 修复的那组缺陷只存在于 rc 模式（死亡的 upvalue 没有回收路径），且表现为
整个捕获图未回收驻留（每个逃逸闭包 ~30 个对象、线性爬升）。本缺陷在 rc/cycle 双模式
同现、量级小（~5% churn 量），受害者与闭包/upvalue 无关，两者不要混淆。

## TIDE 现场相关性

`diag_rc_leak.al`（150 次编辑器开关 + 面板切换 ×5）显示两模式各有 ~+5k/轮的历史增长，先前
归因于 MRU/导航历史等保留态。其中一部分应当就是本缺陷（两模式同现、量级吻合）。这不改变
决策记录 #20 的判决（收集器保留），但"保留态"的成分需要修正。

## 复现

```bash
# /tmp/vm_probe2.al：见下；AL_GC_MODE 取 rc / cycle / full 对比 live 谷值
PROBE_MODE=grow AL_GC_MODE=rc   AL_GC_STATS=1 AL_GC_THRESHOLD=150000 \
  al /tmp/vm_probe2.al 2>&1 | grep GCSTATS
```

```al
#!al
import os
import time
pass_ = 0
while pass_ < 4 {
    r = 0
    while r < 60 {
        junk = {}
        i = 0
        while i < 3000 {
            junk["f" + str(i)] = "value-" + str(i)
            i += 1
        }
        r += 1
    }
    time.sleep(2.5)
    pass_ += 1
}
time.sleep(6.0)
print("PROBE DONE\n")
```

## 根因方向

推断：某个 C++ 结构在容器相关路径上对少量对象做 +1 且永不归还，且该结构不在
`gc_root_walk.h` 枚举的任何 GC 根之中（所以 full 不标记、census 不命名、RC 不归还）。
可能的持有位置：切片切换时操作数栈残留槽位的清退路径、延迟数据释放队列条目的边界、
SlabAlloc'd `vector<Slot>` 增长拷贝与退役缓冲的配对。下一步：在最小复现上
开 `AL_REF_REC=1` 全环回放，再用 `AL_RC_FREE_HELD=1` 对幸存者跑
`ScanExecFramesForPtr`，把"最后一次 +1"的调用者链与"永不 -1"的结构核对一致。

## 2026-11-10 开发方排查轮（release 构建，macOS arm64，HEAD c89f01e9）

### 观测更新：本单记载的 ~5%/churn 单调泄漏特征已消失

同型探针（60×3000 键值双串 dict ×4 轮，同样外加一段清空排队的窗口期）实测：

- rc/cycle 的 live 最低点 22k-51k，落在本单 11-06 记载的 full 基线区间（26.9k-51k）
  内或贴边；8 轮加倍 churn（480 dict）后最低点不爬升（峰值 45.5k，末段回落）。
  按本单 ~5%/轮 的速率模型，8 轮应 +144k，实测为零增长。11-06..11-08 完成的 GC
  修复批次（premature-free 通道的系列闭合修复）已消除本单的主要泄漏量。
- 对 List-append 受害者形态（本单记录的 lastRef 站点 InstIncLocal 操作数栈增长拷贝）
  单独复测：300×500 追加 ×8 轮，末态 live=651（基线=5），该形态干净。
- 纯字符串 churn（无容器）末态 live=7，字符串构建/释放路径干净。

### 残余问题刻画：有界的整只 dict 未回收驻留（非增长型）

dict-churn 形态在 rc/cycle 下始终有 ~5-30 只整只废弃的 dict 包装（rc>0，连同其全部
键值串）驻留到进程退出；规模随 churn 体积保持不变（120 dict 形态 ~30 只、240-480
dict 形态 ~5-8 只），30s 的清空排队窗口期内也不收缩。full 排查模式下同批对象
rc==0，会被正常回收（claim→EndSweep 回收），与本单「full 扫除即清」的记载一致。

### 已排除项（本轮逐一实测、核对）

- 延迟释放积压（pendingDataReleases_）：条目健康（drain 时全部 rc==1 + pin 标志位、
  ghost=0、skipPending=0、退出清零），不是持有者；
- 被放弃的新生对象（prune 的 rc==1 leak-until-teardown 分支）：新增 abandoned 计数接入
  [GCROUND] 后实测 abandoned=0，该分支在本形态零触发（该计数此前没有观测手段，
  已随本轮补齐）；
- temp roots / 候选 pin / candidate 注册表：census 全零；
- full 模式逐轮 SWEEPDBG 的分支记录：驻留对象既不进 grace 也不进 verdict 队列，
  在 full 判定结果中呈现为 marked/claimed（这是 rc 模式持有者导致的状态，
  rc 与 mode 无关的计数差由此产生）。

### 下一步（精确化）

release 构建下的观测手段已穷尽。下一会话用 ASan 构建（LANG_ASAN_ACTIVE 下
MemDebug 缺省开）跑同型小探针 + `AL_GC_MODE=full AL_MEM_DEBUG=1
AL_SWEEPLIVE_ECHO=64 AL_SWEEPLIVE_SCAN=1`：若驻留的包装对象在 full 判定结果中
仍呈 marked，则用根锚点 census 反查持有它的 GC 根；若呈 grace，SWEEPLIVE-SCAN
可直接点名持有链（本单 11-06 的 EXTERNAL/malloc 区命中形态可对照）。REFREC 全环回放
（AL_REF_REC=1）在该构建下可用作幸存者最后一次 +1 调用者链的裁决。

## 2026-11-13 引用记账专项轮（gc.rcAudit 实现完成后的第一次全面核查）

### 工具与修复

1. **`gc.rcAudit()`（universal rc bookkeeping audit，全堆 rc 记账审计）实现完成**：
   在屏障静止的窗口内对全堆逐对象比较 rc 与可枚举强单位（根槽+堆子边+收集器自有
   pin），对不可枚举单位附加全堆反查 holder 点名。本单关注的"rc>0 不可达悬空单位"
   从此由被动排查变为主动的记账核对。
2. **同族修复一（#281 根因，`8393ab2b3`）**：TrThrow 快路径的 longjmp 跳过了抛出帧
   析构，throw 栈顶副本每次抛出泄漏 1 个单位（exception churn 探针 2000/2000 孤儿→0）。
   本单 11-06 记录的"born, referenced once, never returned"形态，在 exception 路径
   上的呈现就是这个根因。
3. **同族修复二（`888daa4bc`）**：safepoint 到达时只 splice newborn 批，漏掉
   data-release TLS 批，分离子代的 pending pin 因此对屏障不可见（造成审计误报 +
   cycle 轮的幻影 corrupt）。补上 splice 后，容器 churn 探针的审计结果归零。

### 残留问题收窄（本单核心悬置项的现状）

容器字面量 churn（`l = [j]` / `d[str(j)] = j`，18 万次构造）仍有 ~1-3% 的
list/dict 以 rc=1、无可枚举 holder、REFREC 全平（imbalanced=0）的状态驻留至退出
（exit canary census=0，teardown 时随根级联可清，说明驻留只存在于运行期）。
三条证据链合并指向：

- REFREC 平衡，说明泄漏单位未经 GcRef/GcUnref（或其配对的释放未执行）；
- flags=0（birth/candidate/pending pin 全部不在），说明与 pin 无关；
- 审计的记账核对在屏障时刻能全额枚举（unaccounted=0），说明单位挂在根级联可清的
  C++ 槽上（teardown 时随根清除释放）。

与 11-06 排查记录的 lastRef 站点（`InstIncLocal` / operand-stack growth copy）
一致：怀疑范围收敛为 slot 级 retain（SlotRetainSlow 路径，不经 GcRef 记账）的
配对释放缺失——REFREC 只在 GcRef/GcUnrefImpl 两个站点记账，slot 级 copy/assign
的 +1 不被记录。

### 下一步（专项轮）

1. 将 RecordRefOp 扩展至 slot 级 retain/unref 路径（SlotRetainSlow/SlotDestroySlow），
   用 REFREC 全平重放点名最后一次 +1 的调用者链。
2. 以 `gc.rcAudit()` 的 corrupt 样本（cycle 轮下模块全局镜像的 1 个 dict 过计数）
   与 stress 轮 heapFrame rc=2/exp=1 两处残留问题作为校准集。
3. 残留问题清零后本单转 resolved；rc-audit CI 门（Phase C15）依赖此转绿。

### 残留对象的持有链定位（2026-11-13 深夜轮，REFREC 冷节点过滤门槛 + ring op history）

`AL_REF_BALANCE_COLD=1`（`5aa7a3bf4`：余额报告取消了 100-op 的冷节点过滤下限）+
ring op history（对发散节点记录完整操作史：rcAfter/frame/slot/caller 逐条）后，
容器字面量孤儿对象当前形态的完整操作史已经可见：

```
+1 rc=2  VM::IntrConv+5272      （字面量构造的 retain）
-1 rc=1  GcRef+204
+1 rc=2  AddTempRoot+80         （temp-root pin）
+1 rc=3  IntrConv+5272
-1 rc=2  IntrConv+5444
-1 rc=1  RemoveTempRoot+80      （temp root 正常移除）
（此后零操作，rc 恒 1）
```

- ring 内 +1/-1 与 rc 数值全程自洽，说明泄漏单位就是出生 pin 单位（出生 rc=1 不进
  ring），且 birth flag 已清（审计 flags=0、canary birthPinned=0、
  abandonedNewborns 计数=0）——属于"flag 已清而单位未释放"的 misfire（清除动作
  漏触发）形态。
- 构造侧 = IntrConv（`[j]`/`{k:v}` 字面量）的 temp-root 交接窗口；~1-3% 的速率
  说明该窗口对时序敏感。
- 下一步精确化：逐条审计 birth-flag 清除路径，核对"flag 清 + 单位释放"的原子性
  （first-ref 仲裁 / prune abandon / prune retire 三路），以 IntrConv 探针
  在 AL_MEM_DEBUG=1（REFREC 缺省开 + 死引用探针）下复跑。

本单维持 open：残留问题已从"任意 C++ 持有"收窄到 IntrConv/temp-root 交接
窗口的单点 misfire；工具链（rcAudit + 冷节点余额史 + exit canary）齐备。

## 2026-11-25 最后一轮全面核查（记账记录全面核对，残留现象证伪，转 resolved）

### 工具增补

rcAudit 新增 `AL_RC_AUDIT_ACCT=<bucket>`（配 `AL_RC_AUDIT_ACCT_RC=<n>`），用于点名
已入账样本的持有者。记账记录干净的对象，在驻留调查中原本是看不到的；此开关会对
指定桶、指定 rc 的对象，执行与 unaccounted 样本相同的持有者搜索和逐项探针
（pin 标志位 / pendingDataReleases_ 条目），并把 [RC-AUDIT-ACCT] 行直接打到 stderr。

### 证据链（当前树，macOS arm64 + AL_MEM_DEBUG=1）

1. **大字典 churn（11-06 原探针）**：rc/cycle/并行三种模式各跑一轮，在清空排队的
   窗口期内用 rcAudit 做全量记账审计，**unaccounted=0**（唯一非零项 = 主帧自指
   heapFrame rc=3/exp=2 的校准样本，各形态下保持不变）。ACCT 点名了全部 rc=1 的
   dict：均为合法持有（wrapper data edge / pending-pin 条目 / 根槽），没有一处悬空。
2. **字面量 churn（11-13 形态，int 值与对象值两种，18 万次构造）**：零驻留
   （审计 audited≈ 全量，对象全部被回收，退出 canary 静默）。
3. **真环 churn（cycle 模式）**：正常回收，corrupt=0。
4. 对"rc live 最低点 vs full live 最低点"差异的重新定性：用同一脚本定点测量
   （gc.liveCount）时，full 的驻留反而更多（52 dict vs rc/cycle 12 dict）。
   full 的 keep-stamp 加上宽限轮次滞后，使死对象比 rc 模式更晚被回收；
   11-06/11-10 的 GCSTATS 采样点差异造出了"rc 驻留 > full"的读数。
   rc 模式的 12 只 dict 全部能在记账记录中枚举。
5. **IntrConv/temp-root misfire 假设证伪**：出生 pin 的三条清除路径（first-ref
   仲裁 / prune abandon / prune retire）逐一核对，flag 清除与单位释放都是配对的
   原子操作；op 史净额 + flags=0 + 全量记账审计干净的组合表明，11-13 观测到的
   "无可枚举持有者"是当时的根枚举范围尚未覆盖所致（earlyWakes / sync payloads /
   call-result retainers / nativeHeld 等枚举项是在那之后补齐的）——所谓残留现象
   其实是观测盲区被补齐的结果，并非真实的 misfire。

### 结论

未回收驻留问题在当前树的全部形态下零复现，rc 记账记录在 rc/cycle/并行/churn
全部形态下闭合。本单转 **resolved**；rc-audit CI 门（Phase C15）的记账断言
以此为准。遗留的观测项：主帧自指 heapFrame rc=3/exp=2 校准信号（审计自身
协调结构的系统性偏移，并非真实的悬空单位）。
