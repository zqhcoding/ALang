#203 — [gc/allocator · 中] string join/concat 高频 churn（反复创建并丢弃对象）在 Windows 主机上 RSS 单调爬升（~200MB 不归还），复用疑似失效

## 类别
内存 / 分配器（SlabAllocator 与 GcString/容器缓冲的复用路径）

## 风险
中：字符串密集型长驻进程（日志拼接、报文组装、模板渲染类负载）在 Windows 主机上内存无界增长，最终 OOM；macOS 侧未复核（需交叉验证）。

## 日期
2026-10-21

## 状态
resolved（2026-10-27 审计方 Windows 全量矩阵复核：mem_suite 29/29 且 mem_gc_string_join PASS——Peak 2.3GB 收敛；状态行 2026-11-16 审计对齐）

## 现象（实测）
`tests/gc/mem_suite/src/mem_gc_string_join.al`（join/concat 字符串churn，活动集仅数 KB）在监控下 RSS 全程单调爬升直至进程退出：

- 10-20 套件轮（合并前二进制）：`FAIL_LEAK (Memory growing steadily: 8.54 -> 5.52kB/sample (not stabilizing, 249950kB not released))`
- 10-21 套件轮（合并后二进制）：`FAIL_LEAK (0 -> 548.8kB/sample (not stabilizing, 192518kB not released))`
- 单独复跑（10-21，脱离套件）：`FAIL_LEAK (8.86 -> 5.6kB/sample, 132276kB not released)`

即该失败先于本次合并就已存在，并非本轮提交引入。增长斜率先升后缓但始终为正，末段不收敛。

已排除项：
- 与 GC 回收频率无关：`AL_GC_THRESHOLD=100`（激进回收，固定阈值模式）下同样 `FAIL_LEAK (9 -> 6.09kB/sample, 242280kB not released)`。被回收的垃圾无法解释留存的内存，疑似对象根本没有被判定为垃圾，或者判定为垃圾后其 slab 缓冲没有被复用。
- 同族场景 `stress_heavy`（对象/字典churn）在 10-20 老二进制上同样 FAIL_LEAK，但在 DeferFree 双退役判定 O(1) 化后（本分支原 unordered_set 索引方案，rebase 后由上游邮戳方案 `329fc317` 承接）转为 `sawtooth peaks stable PASS`（28s）。这说明该场景的"爬升"被扫描拖慢的采样窗口放大，而 string_join 的爬升独立存在，机制不同。

## 根因方向
1. join/concat 产生的大量短命 GcString 与 `std::vector<Slot, Alloc>` 缓冲在 SlabAllocator 的 bucket freelist 中未被有效复用（尺寸类碎片或线程缓存布局），每轮迭代Slab 页持续新增；
2. 或字符串 RC 路径存在每次迭代少量漏计（需在 `AL_MEM_DEBUG=on` + `AL_REF_REC` 排查构建下跑同一场景，看 refOps/unrefOps 的最终收支是否平衡）；
3. 监控的 RSS 判定在 Windows 上受工作集/堆提交策略影响，建议并行输出 `AL_GC_ALLOC_TRACE_MS` 的 SlabAllocator::ReservedBytes 斜率做旁证（堆用量不涨即为 OS 工作集的假象，上涨则说明内存确实未回收）。

## 2026-10-21 增补：同族场景 coro_lifecycle 同样呈现线性爬升
修复 DeferFree 线性扫描（O(1) 索引）后复跑 mem 套件：`stress_heavy` 转 `sawtooth peaks stable PASS`（28s，套件内亦 PASS），但 `coro_lifecycle` 出现同族形态：

- `[coro_lifecycle] FAIL_LEAK (Memory growing steadily: 0.58999999999999997 -> 0.58999999999999997kB/sample (not stabilizing, 60232kB not released), samples=58560)`
- 斜率恒定 0.59 kB/sample（线性、不收敛），10-20 老二进制同场景为 `growth stabilizing: 0.59 -> 0.12` PASS。同负载下尾段是否收敛在两轮间摇摆，属于同一"长churn场景 RSS 缓爬"家族，随负载/调度时序在临界线两侧摆动。
- string_join 当轮 `early=71079kB late=353135kB (continuous growth)`，绝对量继续放大。

结论修正：这不是 string_join 单点问题，而是 Windows 主机上长churn负载的分配器未回收驻留族（string_join / coro_lifecycle / 此前的 stress_heavy 边界形态）；排查方向不变（RC 最终收支 + Slab ReservedBytes 斜率旁证 + bucket freelist 复用率）。

## 复现命令（Windows 主机，仓库根目录）
```powershell
$env:AL_GC_THRESHOLD = '100'   # 已验证与阈值无关，可省略
output\bin\al.exe tests\gc\mem_suite\mem_monitor.al --label sj --interval 0.002 --output sj.json -- `
  output\bin\al.exe tests\gc\mem_suite\src\mem_gc_string_join.al
Get-Content sj.json -Raw | ConvertFrom-Json | Select-Object verdict, verdict_msg
```

## 证据引用
- 监控 JSON（本机临时目录，已提炼关键数字如上）：`baseline≈8-9.5MB`，`final=132-250MB`，`samples 0.7-7 万`，`release_ratio≈1`（peak≈final，进程死亡即"释放"，正是监控定义的泄漏特征）。
- 全套件两轮（10-21）：`gc/mem_suite` 两轮均 FAIL，唯一失败场景即 string_join（stress_heavy 已随 O(1) 索引修复转 PASS）。


## 关联单据（rebase 后与上游对齐）

- `reviews/issues/issue_196_trim_count_release_hang_20261020.md`：上游对同一 DeferFree 双退役判定 O(n²) 家族的处置单据。线性全扫改为读取已退役邮戳（O(1)/push，drain 清戳）修复，即本分支 `329fc317`；本单 stress_heavy 的“采样窗口放大”结论与该家族同源。
- `reviews/issues/issue_191_fa_dead_object_unref_capture2_20261016.md`：上游同日（2026-10-21）对 mem_suite string_join FAIL_LEAK 的排查已确定 `list.append(<堆串>)` 最小漏配形态（interned 干净 / 堆串每迭代累积，CallMethodImm 快路径嫌疑），并缓解了 retired-bytes 压力旁路。与本单 RSS 爬升观察同现象、排查更深，根因方向以其 REFREC 核对专项为准。
