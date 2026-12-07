# Issue #290: [vm/gc] gc.rcAudit 审计游走读 slab 封毒内存：ASan 构建下 test_gc_module_rc_audit / SPEC test_rc_audit 确定性 use-after-poison

- 分类: 运行时（GC 记账审计工具 × ASan 卫生）。这是排查工具的缺陷，与生产回收正确性无关。
- 风险: 中。ASan 构建上 rcAudit 游走确定性崩溃，审计能力在该构建不可用；
  rc 记账审计是 #281/#268 定位的核心手段，ASan 维度的审计通道被本缺陷封锁。
  生产 release/cycle 回收路径不受影响（工具仅在 gc.diag()/rcAudit 显式调用时运行）。
  该工具 2026-11-14 合入仓库（`c47df13c`）+ 2026-11-15 收紧（`fc8fced7d`），两次门禁均为
  release 构建，从未在 ASan 构建上验证过，本缺陷是首次暴露。
- 日期: 2026-11-16（审计轮聚焦门禁发现）
- 状态: resolved（2026-12-07 审计方复核：残余 corrupt>0 信号清零——test_gc_module_rc_audit 与 SPEC test_rc_audit 在当前树上 3/3 rc=0，两个负载 corrupt 均为 0（freed-but-linked 节点与弱容器 pin 记账延迟由后续 GC 批次闭合）；工具卫生（游走先探针后读）此前已闭，本单全部问题收口。2026-11-16 开发方。游走已加固：DiagRound 的子边走查、
  rc-diff 走查与三处 collector 登记表（newborn/candidate/pendingDataReleases）
  全部在读取前做 slab 封毒探测，命中则记 corrupt 样本并继续（审计的职责是报告
  损坏，不是自己因封毒崩溃），两个守卫（test_gc_module_rc_audit + SPEC test_rc_audit）从
  SIGABRT 转为断言失败（带 expected-red TODO 头）。残余问题：守卫断言的
  `corrupt>0` 是真信号——堆上存在 freed-but-linked 节点（rc 已释放仍被
  all-objects 链/登记表引用），以及弱容器 key 的 referent 在三次显式 collect 后
  仍存活的 pin 记账记录延迟（#268 家族），待专门收尾；本单的工具卫生问题已闭。

## 观测行为（实测，2026-11-16 本机 macOS arm64 ASan 构建，HEAD c381833c）

1. `output/bin/al tests/gc/test_gc_module_rc_audit.al` → rc=134，确定性复现：

```
==NNNN==ERROR: AddressSanitizer: use-after-poison on address 0x00010700f07c
READ of size 4 at 0x00010700f07c thread T0
    #0 0x0001041920a8 in std::__1::__cxx_atomic_load<unsigned int>(...)+0x70
       (output/bin/al:arm64+0x10002a0a8)
```

   符号核验（nm）：pc = `__cxx_atomic_load<unsigned int>` +0x70，即一次 4 字节
   refcount（或标志位）原子读，对象头已进 slab 封毒区（ASan 构建的 free 封毒）。
   符号器输出受限（atos 在该环境不可用），#1 起的调用帧未符号化。按工具的
   游走逻辑判断，这是 census/审计遍历对已释放槽位头的读取。
2. SPEC 镜像用例同一缺陷：`tests/SPEC/17_memory_governance/9_rc_audit/test_rc_audit.al`
   （import gc 单依赖，无 http/logging 干扰）套件轮同败，与上述是同一缺陷。
3. 套件聚焦轮内 gc 模块其余测试全部通过（mode_matrix/stats_surface PASS），
   仅审计游走路径触发。

## 影响

- ASan 构建上 `gc.rcAudit()`/诊断轮不可用。#281 抛出传输泄漏、#268 slot 级
  retain 配对缺失等记账缺陷的定位工具，在其最主要的深挖构建上失能；
- 若审计游走对已释放槽位的读取是设计内行为（枚举含死亡对象），则需以
  ASan 无害方式实现（快照头或解封毒读），否则审计结论本身不可信。

## 根因方向（审计方）

`gc.rcAudit`/DiagRound 的堆游走（gc_diag.cc census/审计屏障采样）对已释放
slab 槽位的 4 字节 refcount 原子读未豁免 ASan 封毒。对比：#190 修复后的
carve 封毒 + free 封毒在 ASan 构建无条件生效，任何已释放槽位头读取都触发
use-after-poison。修复方式由开发方裁量：

1. 游走前按 slab 元数据跳过已释放槽位（与 SLABLIVE/现场排查读取遵守同一豁免
   纪律——现有排查读取已有一套「ReadAtOffset 慢路径」处理，复用其解封毒/快照协议）；
2. 或审计屏障时刻先做一次 census 快照（锁下拷贝头字段）再离线分析；
3. 修复验收 = `tests/gc/test_gc_module_rc_audit.al` + SPEC `test_rc_audit` 在
   ASan 构建直跑 rc=0，且 release 下审计结论与现有基线一致（无判据漂移）。

## 复现命令

```bash
# ASan 构建（仓库当前 -A 状态）
output/bin/al tests/gc/test_gc_module_rc_audit.al    # rc=134, use-after-poison @ __cxx_atomic_load<unsigned>
output/bin/al tests/SPEC/17_memory_governance/9_rc_audit/test_rc_audit.al
```

## 复现测试用例

- 现存守卫即复现：`tests/gc/test_gc_module_rc_audit.al`（2026-11-14/15 于 release
  门禁全部通过）与 `tests/SPEC/17_memory_governance/9_rc_audit/test_rc_audit.al`；
- 修复验收 = 两守卫 ASan 直跑通过 + rcAudit 结论在 release 复跑一致。

## SPEC 引用

SPEC §17 内存治理（gc 模块的审计能力；rc 记账审计是治理契约的现场排查手段）。

## 源码证据

- `lang/c/vm/gc_diag.cc` DiagRound/审计采样（`c47df13c` 引入，`fc8fced7d` 收紧）；
- ASan 报告：READ of size 4 @ `__cxx_atomic_load<unsigned int>`+0x70，对象头
  位于封毒区（slab free 路径无条件封毒，#190 修复后语义）。
