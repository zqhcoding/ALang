# Issue #268 — [vm/内存滞留·中] 容器大容量 churn 后少量字符串/元素对象 rc>0 却不可达：rc 与 cycle 双模式同滞留、full 扫除即清（持有者在全部已追踪根面之外）

- **分类**: 运行时（GC × 引用记账）——滞留（非内存安全；rc 单元多而不还，对象永久占用）
- **风险**: **中**（长驻进程慢性爬升；正确性无影响；cycle 模式同样存在 ⇒ 非进程默认模式翻转引入，cycle 时代已存在；速率约为 churn 总量的 ~5%）
- **日期**: 2026-11-06
- **状态**: **open（红方完成现象取证与持有面排除；根因定位移交引用记账专项）**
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
