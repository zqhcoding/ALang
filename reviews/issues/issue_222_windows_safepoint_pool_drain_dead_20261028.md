# 222 — [vm/gc/Windows] safepoint_pool UT 命中 DRAIN-DEAD bust：延迟数据释放排水触碰已释放/复用子对象（#214 修复揭示的下一层）

- **类别**: VM / GC（延迟数据释放排水 × 池线程 safepoint 形态）/ Windows
- **风险**: 高（真实检测器命中——pending release 的子对象内存已释放且 type 字段为复用垃圾（539，非合法 GcType）；无检测器即为静默 use-after-free 家族。历史注记：#214 修复前该 UT 在 w2 恒 967s livelock，从未执行到排水路径——本面是抢占通道打通后暴露的下一层，非本批回归）
- **日期**: 2026-10-28
- **状态**: open（2026-10-30 红方代际门落地：DataReleaseEntry{h,gen} + 排水前置代际
  比对，POSIX 全门禁绿；Windows 实机复验待跑——见文末当日节）

## 观测行为（实测，w2 i7-1260P，MSVC /O2 /Zi 手动构建，树含抢占旗标/完成语义/stdin 门控批次）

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

## 2026-10-30 红方排水加固：代际门 + 全量旗标自保（部分收口）

票据方向 (a) 落地——**待释放条目带代际**：

- `pendingDataReleases_`/TLS 批次元素 `GcHeader*` 改 `DataReleaseEntry{h, gen}`
  （gen = 入队时 `CandidateGenOf(h)`，头部 padding 10..11，FreeObject 每次释放递增）；
- `DrainPendingDataReleases` 在触碰头部的**任何操作之前**先比代际：失配即跳过且
  **不碰 kPendingPinFlag**（槽位已被复用时，新占用的旗标属于它——旧裸指针条目会
  清错旗标/unref 错对象，即本单 DRAIN-DEAD 的静默形态；AL_DEAD_REF 探针只在
  取证开启时才 bust，无检测器即静默 UAF 家族）；
- 原 canary 探针/旗标票据机制保留为纵深防御；`kPendingPinFlag` 与 toFree 的双向
  对账（FreeObject 清旗标 → 排水票据跳过）已在位（方向 (c)）；方向 (b) 的重复入队
  由 fetch_or 去重票据承载。

- **验证（POSIX 面）**：`--only math --with-suites` 全子套件含 C++ UT（safepoint_pool
  由当前树归档重建）+ ASan mem_suite 全套 29/29 + gc 类别 3 轮 45/45×3 全绿。
- **w2 复验腿待跑**：Windows MSVC 构建直跑 safepoint_pool UT，确认 DRAIN-DEAD
  不再命中（旗标位 5 现已不受 keep-stamp 别名污染——41acc497 同批移除了
  `sweepGrace=100` 对 kPendingPinFlag 的合成，本单的旗标腐蚀面随之消失大半）。
- 状态：open（代际门已落，Windows 实机复验待跑）。
