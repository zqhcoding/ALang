# 143 — [VM/GC 分配器] #135 有界 refill 后共享 freelist 深驻留:每轮清空→超量 carve→慢 plateau(macOS ASan mem_suite FAIL_LEAK 伪影)

- **分类**: VM 内存(分配器驻留低效,有界;非泄漏,非正确性缺陷)
- **风险**: **低-中**(驻留超量有界且最终 plateau;但把 macOS ASan mem_suite 的 exception_churn/rc_intrinsic_churn 拉进判定窗口产生固定红点,掩盖新增回归)
- **日期**: 2026-10-08
- **状态**: open(#135 修复的残余形态;Windows ASan 门禁不受影响)

## 现象(实测,macOS,`AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_SLAB_DEPTH=1`)

`mem_exception_churn.al`:live 恒平(19±3,GC 回收完全正常)而 `slabPages` 单调爬升
9→35(M:N)/ 9→30(`AL_CO_MN=0` 单 worker 对照——**单线程同样棘轮**,排除跨线程交接解释);
尾部仍缓慢爬升(34→35)但趋稳。[GCPAGES] 深度扩展显示:

```
b128=15(f=7478,c=209)   # 页 15×511 槽=7665,f+cache+live≈7660 → 槽位守恒 ✓
b64=4(f=3940,c=197) b96=6(f=3922,c=155)
```

**共享 freelist 驻留数千槽,同时页数仍在超量 carve**。机制:有界 refill(kRefillBatch=64)
相对每轮分配需求偏小 → 每轮内共享 freelist 被 worker 们取空 → 空窗瞬间 Refill 走 carve 新页
→ 新页槽位大部分未及使用,随后经溢出返还回流共享 freelist → 页数超出稳态需求后 plateau
(有界,非无界增长;与 #135 修复前的"永不复用"棘轮不同)。

## 与 mem_suite 判定的关系

macOS ASan 下 `exception_churn`(+896kB/尾斜率 336kB/s)与 `rc_intrinsic_churn`
(+3712kB/尾斜率 4544kB/s)FAIL_LEAK:判定窗口恰覆盖 ramp 段(ASan 慢化拉长 ramp),
 ReservedBytes(PageCount×64KB)随页数爬升被记为增长。Windows ASan 同用例全绿
(#135 关单验证),系时序差异未把 ramp 拉进窗口。守恒校验(页×槽 = f+cache+live)证明
无槽位丢失,判定为**驻留超量伪影**而非泄漏。

## 影响

- macOS ASan mem_suite 固定 27/29(两个红点),套件噪声;
- 长跑应用驻留比稳态需求高数十 MB 量级后企稳(FA 类下游影响有限)。

## 根因方向与候选修复(未实施)

1. refill 批量按共享 freelist 深度自适应(深度大时多取,如 min(深度, 256));
2. 或 ReturnSurplus 高水线下调(256→更小),减少单线程 cache 滞留、平滑供给节奏;
3. 或 carve 前二次检查共享 freelist(页互斥锁内本就有 freelist,carve 与取槽同锁,
   空窗应为真供给耗尽——需解释为何 7478 深度仍会耗尽:每轮需求 ≈ 阈值 5000 + 分散在
   各 worker cache 的滞留,滞留量随线程数放大)。

## 复现

```bash
AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_SLAB_DEPTH=1 output/bin/al \
  tests/gc/mem_suite/src/mem_exception_churn.al 2>probe.log
# 观察 [GCPAGES] f= 与页数走向;[GCSTATS] live 恒平而 slabPages 爬升
bash tests/gc/mem_suite/run.sh   # macOS ASan 下 exception_churn/rc_intrinsic_churn FAIL_LEAK
```

关联:#135(棘轮修复,本单为其残余形态);#141(共享 freelist 深驻留是该单写者落点
漂移的放大器,但修复本单不解决 #141)。
