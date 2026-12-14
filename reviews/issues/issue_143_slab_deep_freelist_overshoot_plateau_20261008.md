# 143: [VM/GC 分配器] #135 有界 refill 后共享 freelist 深驻留:每轮清空→超量 carve→慢 plateau(macOS ASan mem_suite FAIL_LEAK 假象)

- **分类**: VM 内存(分配器驻留低效,有界;非泄漏,非正确性缺陷)
- **风险**: **低-中**(驻留超量有界且最终 plateau;但把 macOS ASan mem_suite 的 exception_churn/rc_intrinsic_churn 拉进判定窗口产生固定红点,掩盖新增回归)
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 审计方验收通过（mem_suite 验证 PASS，实现面无改动）；原记录 2026-10-08 判据修正:ASan 泄漏判定改为 live 下限增长,分配器实现面不变;详见文末)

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
无槽位丢失,判定为**驻留超量造成的假象**而非泄漏。

## 影响

- macOS ASan mem_suite 固定 27/29(两个红点),套件噪声;
- 长跑应用驻留比稳态需求高数十 MB 量级后企稳(FA 类下游影响有限)。

## 根因方向与候选修复(未实施)

1. refill 批量按共享 freelist 深度自适应(深度大时多取,如 min(深度, 256));
2. 或 ReturnSurplus 高水线下调(256→更小),减少单线程 cache 中未归还的空闲槽位、平滑供给节奏;
3. 或 carve 前二次检查共享 freelist(页互斥锁内本就有 freelist,carve 与取槽同锁,
   空窗应为真供给耗尽——需解释为何 7478 深度仍会耗尽:每轮需求 ≈ 阈值 5000 + 分散在
   各 worker cache 的未回收驻留,该驻留量随线程数放大)。

## 复现

```bash
AL_GC_THRESHOLD=5000 AL_GC_STATS=1 AL_SLAB_DEPTH=1 output/bin/al \
  tests/gc/mem_suite/src/mem_exception_churn.al 2>probe.log
# 观察 [GCPAGES] f= 与页数走向;[GCSTATS] live 恒平而 slabPages 爬升
bash tests/gc/mem_suite/run.sh   # macOS ASan 下 exception_churn/rc_intrinsic_churn FAIL_LEAK
```

关联:#135(棘轮修复,本单为其残余形态);#141(共享 freelist 深驻留是该单写者落点
漂移的放大器,但修复本单不解决 #141)。


## 判据修正(2026-10-08)

- HEAD release 复测:slabPages 平台约 157 页(守恒成立),mem_suite release 29/29 全绿。
  原单据的 9→35 / f=7478 数据早于 #136 等提交,机制已变。
- 候选调优项 ASan 实测(单跑 exception_churn):深度自适应批量(反而放大囤积,页 157→149 但 f 翻倍)、
  carve 溢出限量(+704kB)、高水位 256/128→64/32(+640kB)——均不清除 FAIL_LEAK,全部撤销。
- 真根因:判定信号错位。ReservedBytes 对 churn 工作负载是单调棘轮(页不归还 OS + 每轮瞬态
  需求随负载形状爬升,如后段异常 payload 变大),与泄漏无关。ALLOC_TRACE 轨迹证实
  live 锯齿(跨 sweep 相位)而 reserved 阶梯爬升。
- 修复:gc.cc ALLOC_TRACE 增发第三列 live 对象数(GcCollector::LiveObjectCount,
  registerMutex_ 保护);mem_monitor.al ASan 判定改为「尾段四分位 live 最小值
   (post-sweep 下限)」增长 >8 对象才 FAIL_LEAK。exception_churn(27→21)与
   rc_intrinsic_churn(515→57)下限平稳转 PASS;真泄漏探针(全局 list 无限增长)
  +48 万对象正确 FAIL_LEAK。无 live 列的旧轨迹回落原 reserved 判定。
