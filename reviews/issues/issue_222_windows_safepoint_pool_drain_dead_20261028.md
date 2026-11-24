# 222 — [vm/gc/Windows] safepoint_pool UT 命中 DRAIN-DEAD bust：延迟数据释放排水触碰已释放/复用子对象（#214 修复揭示的下一层）

- **类别**: VM / GC（延迟数据释放排水 × 池线程 safepoint 形态）/ Windows
- **风险**: 高（真实检测器命中——pending release 的子对象内存已释放且 type 字段为复用垃圾（539，非合法 GcType）；无检测器即为静默 use-after-free 家族。历史注记：#214 修复前该 UT 在 Windows 主机恒 967s livelock，从未执行到排水路径——本面是抢占通道打通后暴露的下一层，非本批回归）
- **日期**: 2026-10-28
- **状态**: resolved（2026-10-30 红方代际门落地：DataReleaseEntry{h,gen} + 排水前置代际
  比对，POSIX 全门禁绿；2026-10-31 Windows 主机复验腿通过——safepoint_pool UT 全 5 探针 PASS、
  DRAIN-DEAD 未触发，见文末当日节；台账行同步）

## 观测行为（实测，Windows 实机（i7-1260P，MSVC /O2 /Zi 手动构建，树含抢占旗标/完成语义/stdin 门控批次）

```
[DRAIN-DEAD] pending release on freed child: h=0000021B44740730 type=539
exit=-1073741819        （0xC0000005——DRAIN-DEAD 探针的受控 bust）
```

- WER 全堆 dump 早已捕获（`alang_ut_safepool*.dmp`，13:03/15:29 两份）——套件内
  FAIL（6s 退出）与手动直跑一致，确定性 3/3。
- probe 站点：延迟数据释放排水（`FlushThreadDataReleaseBatch` 的 pending
  entries 检查——free-site canary 命中即 bust）。type=539 = 头部内存已被复用
  改写，非合法 GcType。

## 与既有单据的关系

- #214（本 UT 的 967s livelock）：抢占通道修复后 UT 推进到排水路径，暴露本面
  ——同一 UT 的两层缺陷，livelock 层已修。
- #207/#191（EndSweep 排水 UAP 家族 + 统一释放收口）：同域不同面——本面是
  pendingDataReleases_ 的延迟数据释放条目（kPendingPinFlag 邻域）在池线程
  safepoint 形态下的过早自由。

## 根因方向

pending 数据释放条目的子对象在排水处理前被另一路径释放并复用——跨线程释放
记账（池线程 + 屏障收集）在 Windows 时序下的窗口。修复方向与 #207 同族：
(a) 排水条目处理前的 shadow 代际/所有权验证（MarkVerifyLooksFreed 同法先
行）；(b) 消灭重复入队（DeferDataChildRelease 与 sweep 收集的互斥窗口收紧）；
(c) kPendingPinFlag 与 toFree 的双向对账。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后（套件内恒现）：
powershell -File tests\run.ps1 -single -only fs -withSuites    # ut/safepoint_pool FAIL(6s)
# 或手动编译 tests/ut/safepoint_pool（全语言档案）直跑，输出 DRAIN-DEAD 行
```

## 已落处置

- run.ps1 对 safepoint_pool 增加 Windows SKIP（与 async_preempt 同款；POSIX
  门禁承载 safepoint quorum/池线程契约——macOS/Linux 全绿）。

## 2026-10-30 红方排水加固（代际门试错 → canary 门落地，部分收口）

**第一版代际门已回退（fb6aa57 前身）**：条目带 `CandidateGenOf` 代际（头部 padding
10..11）在排水前置比对。**该代际不单调**——padding 10..11 位于 free-site canary
qword [8..16) 之内，free 路径 paint 后有代际再自增，但 quarantine 溢出的 **seal 路
径重 paint canary 而不 bump 代际**——seal 后代际回卷，复用槽位的代际与陈旧条目碰撞
→ 排水 unref 错对象。stress 轮 use-after-poison 3/5 复现（A/B 关门 0/5 定位）。

**第二版（canary 门，fb6aa57）**：排水在票据之前用 **free-site canary** 判死
（SafeReadQword 读 shadow/canary，不碰 live 语义，对已释放内存安全）——死子跳过且
不碰任何旗标，复用槽位新占用的 pending-pin 旗标完好。plain release 构建（无 canary
paint）下该门惰性，票据纪律不变。**教训入账：头部 padding 10..11 的代际语义被
canary paint 共享，任何新比对不得使用它。**

- 验证：stress 形态 6/6 绿；basic+SPEC 385/385、UT 65/65（safepoint_pool 树内重建
  PASS）、ASan mem_suite 29/29。
- **Windows 主机复验腿待跑**：Windows MSVC 直跑 safepoint_pool UT（plain release 下 canary
  门惰性——Windows 主机面由 41acc497 的旗标别名消除 + 票据承载）。
- 状态：resolved（2026-10-31 Windows 主机复验腿通过，见下节）。

## 2026-10-31 Windows 复验腿通过（resolved）

Windows 主机（Windows 11，MSVC Release，现行 HEAD）直跑 `safepoint_pool` UT：**全 5 探针
PASS**（fresh-exec call / parallel mark churn 3896ms / single-worker churn 7748ms /
RunFunctionToCompletion ×2 双模式），**DRAIN-DEAD 未触发**——canary 陈旧条目门 +
41acc497（keep 印记位域修复）联合消除了 Windows 排水崩溃面。run.ps1 的 Windows
SKIP 撤除（套件内以 `ut_budget.txt`=60s 承载 Windows 主机速度：并行+单 worker churn 约
14s，超出旧 10s runner 预算的 TIMEOUT 已用预算标记解决）。

同批相邻事实：套件内 coro_abandon 一次 FAIL_CRASH（0xC0000005，914 采样）未在
3 次 monitor 复现中重现——判为 #238 家族（接收者过早释放）的负载相关偶发投影，
随该族修复收口。
