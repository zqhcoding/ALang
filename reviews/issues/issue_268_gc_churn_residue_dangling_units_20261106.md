# Issue #268 — [vm/内存滞留·中] 容器大容量 churn 后少量字符串/元素对象 rc>0 却不可达：rc 与 cycle 双模式同滞留、full 扫除即清（持有者在全部已追踪根面之外）

- **分类**: 运行时（GC × 引用记账）——滞留（非内存安全；rc 单元多而不还，对象永久占用）
- **风险**: **中**（长驻进程慢性爬升；正确性无影响；cycle 模式同样存在 ⇒ 非进程默认模式翻转引入，cycle 时代已存在；速率约为 churn 总量的 ~5%）
- **日期**: 2026-11-06
- **状态**: **resolved（2026-11-25 收网轮：账本全面核查零悬空，残面证伪为观测盲区收敛；详见文末收网轮记录）**
- **关联**: rc 默认模式翻转后的 VM 机制守护测试（`tests/gc/test_gc_vm_mechanics_rc.al`，该测试证伪了机制面泄漏，从而把本家族隔离到纯容器 churn）；drain-only 收割修复（与本家族无关的独立缺陷，闭包捕获图 rc 泄漏，已先行修复）

## 观测行为（实测，macOS arm64 release 构建）

纯容器 churn（每轮 60 次 ×（3000 键 dict + 3000 元素 list），4 轮 + 排空窗）：

```
AL_GC_MODE=rc    live 谷值滞留 ~72k（str=72,527，SLABTREND b1 alloc-free 差值同量级）
AL_GC_MODE=cycle live 谷值滞留同量级（环收集器 island 恒 0，不回收）
AL_GC_MODE=full  live 谷值回落到基线带（26.9k~51k 震荡，无趋势）
```

即：**满扫判死 ⇒ 不可达；rc>0 ⇒ 引用计数多一个永不归还的单位**。两模式一致排除
"模式翻转引入"；island=0 排除用户环；REFBALANCE（AL_MEM_DEBUG=1 全量记账）无质量性
失衡（17 个热节点、增量 ±小、为地址复用噪声）。

## 受害者取证（AL_GC_MODE=full + AL_SWEEPLIVE_SCAN=1）

```
[SWEEPLIVE] obj=0x... type=1 cls=List count=1
[SWEEPLIVE-SCAN] level=0 node=0x... (List, path=victim)
    EXTERNAL: no GC-object holder - the reference lives in C++ memory
    outside every traced surface
[CRASH] victim node-op summary: refOps=1 lastRef caller=VM::InstIncLocal+0x2ec
    / vector<Slot, SlabAlloc<Slot>>::__assign_with_size+0x2c8 | unrefOps=0
```

- 受害者类型集中在 List（及字符串值），`refOps=1 / unrefOps=0`：出生后被某 C++ 站点
  引用一次、该单位永不归还。
- 扫描裁决"所有已追踪根面之外"：`gc_root_walk.h` 枚举的全部 C++ 根结构、执行帧栈、
  slab 均无持有者；malloc 区命中形似帧槽/操作数栈数组。
- lastRef 站点指向操作数栈（SlabAlloc'd `vector<Slot>`）在 `InstIncLocal` 内的增长拷贝。

## 与已修复的闭包 upvalue 泄漏的区分

`38788633` 修复的家族是 **rc 专属**（死 upvalue 无收割者）且**整捕获图滞留**（每逃逸
闭包 ~30 对象、线性爬升）。本家族在 rc/cycle 双模式同现、量级小（~5% churn 量）、受害
者与闭包/upvalue 无关。勿混淆。

## TIDE 现场相关性

`diag_rc_leak.al`（150 次编辑器开关 + 面板切换 ×5）两模式各 ~+5k/轮的历史增长，先前
归因为 MRU/导航历史等保留态——其中一部分应即本家族（两模式同现、量级吻合）。不改变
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

某 C++ 结构在容器相关路径上对少量对象取 +1 且永不归还，且该结构不在
`gc_root_walk.h` 的任何已枚举根面上（故 full 不标记、census 不命名、RC 不归还）。
候选面：切片切换时操作数栈残槽的清退路径、延迟数据释放票据的边界、SlabAlloc'd
`vector<Slot>` 增长拷贝与退役缓冲的配对。下一步：最小复现上开 `AL_REF_REC=1` 全环
回放 + `AL_RC_FREE_HELD=1` 对幸存者跑 `ScanExecFramesForPtr`，把"最后一次 +1"的
调用者链与"永不 -1"的结构对上。

## 2026-11-10 红方取证轮（release 构建，macOS arm64，HEAD c89f01e9）

### 观测更新：单内 ~5%/churn 的单调泄漏签名已消失

同型探针（60×3000 键值双串 dict ×4 轮 + 排空窗）实测：

- rc/cycle 谷值 22k-51k，落在本单 11-06 记载的 full 基线带（26.9k-51k）内/贴边；
  8 轮加倍 churn（480 dict）谷值不爬升（峰值 45.5k，末段回落）——按单内 ~5%/轮
  速率模型 8 轮应 +144k，实测为零增长。11-06..11-08 落地的 GC 批次（premature-free
  通道闭合族）已消除本单的主要量。
- List-append 受害者形态（单内 lastRef 站点 InstIncLocal 操作数栈增长拷贝）单独
  复测：300×500 追加 ×8 轮，末态 live=651（基线=5）——该形态干净。
- 纯字符串 churn（无容器）末态 live=7——串构建/释放路径干净。

### 残余面刻画：有界的整 dict 滞留（非增长型）

dict-churn 形态在 rc/cycle 下恒有 ~5-30 只**整只废弃 dict 包装**（rc>0 + 其全部
键值串）滞留到进程退出；规模随 churn 体积恒定（120 dict 形态 ~30 只、240-480
dict 形态 ~5-8 只），30s 排空窗不收缩。full 取证模式下同批对象 rc==0 被收走
（claim→EndSweep 正常回收）——与单内「full 扫除即清」一致。

### 已排除面（本轮逐一实测/核对）

- 延迟释放积压（pendingDataReleases_）：条目健康（drain 时全部 rc==1 + pin 旗标、
  ghost=0、skipPending=0、退出清零）——不是持有者；
- 弃儿新生儿（prune 的 rc==1 leak-until-teardown 分支）：新增 abandoned 计数接入
  [GCROUND] 后实测 **abandoned=0**——该分支在本形态零触发（该计数此前无观测面，
  已随本轮补齐）；
- temp roots / 候选 pin / candidate 注册表：census 全零；
- full 模式逐轮 SWEEPDBG 分支账：滞留对象既不进 grace 也不进 verdict 队列——
  在 full 判定面呈现为 marked/claimed（rc 模式持有者使然，rc 与 mode 无关的
  计数差由此产生）。

### 下一步（精确化）

release 构建观测面已穷尽。下一会话用 **ASan 构建**（LANG_ASAN_ACTIVE 下
MemDebug 缺省开）跑同型小探针 + `AL_GC_MODE=full AL_MEM_DEBUG=1
AL_SWEEPLIVE_ECHO=64 AL_SWEEPLIVE_SCAN=1`：滞留包装对象在 full 判定面若仍呈
marked，则用根锚点 census 反查持有根面；若呈 grace，SWEEPLIVE-SCAN 直接点名
持有链（单内 11-06 的 EXTERNAL/malloc 区命中形态可对照）。REFREC 全环回放
（AL_REF_REC=1）在该构建下可用作幸存者最后 +1 调用者链的裁决。

## 2026-11-13 引用记账专项轮（gc.rcAudit 落地后的首轮收网）

### 工具与修复

1. **`gc.rcAudit()`（universal rc bookkeeping audit）落地**：屏障静止窗口对全堆
   逐对象 diff rc vs 可枚举强单位（根槽+堆子边+收集器自有 pin），不可枚举单位
   附全堆反查 holder 点名。本单的"rc>0 不可达悬空单位"从被动取证变为**主动账本**。
2. **同族修复一（#281 根因，`8393ab2b3`）**：TrThrow 快路径 longjmp 跳过抛出帧
   析构——throw 栈顶副本每抛泄漏 1 单位（exception churn 探针 2000/2000 孤儿→0）。
   本单 11-06 记录的"born, referenced once, never returned"形态在 exception 路径
   的呈现即此根因。
3. **同族修复二（`888daa4bc`）**：safepoint 到达只 splice newborn 批、漏
   data-release TLS 批——分离子代的 pending pin 对屏障不可见（审计误报 +
   cycle 轮幻影 corrupt）。补 splice 后容器 churn 探针审计面归零。

### 残面收窄（本单核心悬置面的现状）

容器字面量 churn（`l = [j]` / `d[str(j)] = j`，18 万次构造）仍有 **~1-3% 的
list/dict 以 rc=1、无可枚举 holder、REFREC 全平（imbalanced=0）滞留至退出**
（exit canary census=0——teardown 根级联可清，滞留为运行期态）。三条证据链
合并指向：

- REFREC 平衡 → 泄漏单位**未经 GcRef/GcUnref**（或其配对释放未跑）；
- flags=0（birth/candidate/pending pin 全不在）→ 非 pin 面；
- 审计账本在屏障时刻可全额枚举（unaccounted=0）→ 单位挂在根级联可清的
  C++ 槽上（teardown 时随根清除释放）。

与 11-06 取证的 lastRef 站点（`InstIncLocal` / operand-stack growth copy）
一致：**怀疑面收敛为 slot 级 retain（SlotRetainSlow 路径，不经 GcRef 记账）
的配对释放缺失**——REFREC 只在 GcRef/GcUnrefImpl 两个站点记账，slot 级
copy/assign 的 +1 不可见。

### 下一步（专项轮）

1. RecordRefOp 扩展至 slot 级 retain/unref 路径（SlotRetainSlow/SlotDestroySlow），
   REFREC 全平重放点名最后 +1 的调用者链。
2. 以 `gc.rcAudit()` 的 corrupt 样本（cycle 轮模块全局镜像面 1 个 dict 过计数）
   与 stress 轮 heapFrame rc=2/exp=1 两个残面为校准集。
3. 残面清零后本单转 resolved；rc-audit CI 门（Phase C15）依赖此转绿。

### 残面持有链定位（2026-11-13 深夜轮，REFREC 冷节点门 + ring op history）

`AL_REF_BALANCE_COLD=1`（`5aa7a3bf4`：余额报告去掉 100-op 冷节点地板）+
ring op history（发散节点全操作史：rcAfter/frame/slot/caller 逐条）后，
容器字面量孤儿的当前化身操作史完整可见：

```
+1 rc=2  VM::IntrConv+5272      （字面量构造的 retain）
-1 rc=1  GcRef+204
+1 rc=2  AddTempRoot+80         （temp-root pin）
+1 rc=3  IntrConv+5272
-1 rc=2  IntrConv+5444
-1 rc=1  RemoveTempRoot+80      （temp root 正常移除）
（此后零操作，rc 恒 1）
```

- ring 内 +1/-1 与 rc 数值全程自洽 → **泄漏单位 = 出生 pin 单位**（出生 rc=1
  不进 ring），且 birth flag 已清（审计 flags=0、canary birthPinned=0、
  abandonedNewborns 计数=0）——**flag 已清而单位未释放**的 misfire 形态。
- 构造面 = IntrConv（`[j]`/`{k:v}` 字面量）的 temp-root 交接窗口；~1-3% 速率
  = 窗口时序敏感。
- 下一步精确化：审计 birth-flag 清除路径逐一核对"flag 清 + 单位释放"原子性
  （first-ref 仲裁 / prune abandon / prune retire 三路），以 IntrConv 探针
  在 AL_MEM_DEBUG=1（REFREC 缺省开 + 死引用探针）下复跑。

**本单维持 open**：残面已从"任意 C++ 持有"收窄到 IntrConv/temp-root 交接
窗口的单点 misfire；工具链（rcAudit + 冷节点余额史 + exit canary）齐备。

## 2026-11-25 收网轮（账本全面核查，残面证伪，转 resolved）

### 工具增补

rcAudit 新增 `AL_RC_AUDIT_ACCT=<bucket>`（配 `AL_RC_AUDIT_ACCT_RC=<n>`）**已入账
样本持有面点名**——账本干净面对滞留调查不可见，此开关对指定桶、指定 rc 的对象
跑与 unaccounted 样本同款的持有者搜索 + 逐面探针（pin 旗标 / pendingDataReleases_
条目），stderr 直印 [RC-AUDIT-ACCT] 行。

### 证据链（当前树，macOS arm64 + AL_MEM_DEBUG=1）

1. **大字典 churn（11-06 原探针）**：rc/cycle/并行三轮，排空窗内 rcAudit 全账本
   审计 **unaccounted=0**（唯一非零 = 主帧自指 heapFrame rc=3/exp=2 校准面，跨形态
   恒定）。ACCT 点名全部 rc=1 dict：合法持有（wrapper data edge / pending-pin
   条目 / 根槽），无一面悬空。
2. **字面量 churn（11-13 形态，int 值与对象值两种，18 万次构造）**：零滞留（审计
   audited≈ 全量回收，退出 canary 静默）。
3. **真环 churn（cycle 模式）**：正常回收，corrupt=0。
4. **"rc 谷值 vs full 谷值"差异的重新定性**：同脚本点位测量（gc.liveCount）下
   full 滞留**更多**（52 dict vs rc/cycle 12 dict）——full 的 keep-stamp + 宽限
   轮次滞后使死对象晚于 rc 模式回收；11-06/11-10 的 GCSTATS 采样点差异造出了
   "rc 滞留 > full"的读数。rc 模式的 12 只 dict 全部账本可枚举。
5. **IntrConv/temp-root misfire 假设证伪**：出生 pin 三条清除路径（first-ref
   仲裁 / prune abandon / prune retire）逐一核对均 flag 清除与单位释放配对原子；
   op 史净额 + flags=0 + 全账本审计干净的组合表明，11-13 观测的"无可枚举持有者"
   是当时根枚举面尚未覆盖（earlyWakes / sync payloads / call-result retainers /
   nativeHeld 等面系其后补齐）——残面系**观测盲区收敛**，非真实 misfire。

### 结论

滞留面在当前树全部形态零复现，rc 记账账本在 rc/cycle/并行/churn 全形态下闭合。
本单转 **resolved**；rc-audit CI 门（Phase C15）的账本断言面以此为准。遗留观测面：
主帧自指 heapFrame rc=3/exp=2 校准信号（审计自身协调器面的系统偏移，非真实悬空）。
