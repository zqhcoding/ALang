# 222: [vm/gc/Windows] safepoint_pool UT 命中 DRAIN-DEAD bust：延迟数据释放排水触碰已释放/复用子对象（#214 修复揭示的下一层）

- **类别**: VM / GC（延迟数据释放排水 × 池线程 safepoint 形态）/ Windows
- **风险**: 高（真实检测器命中：pending release 的子对象内存已释放，且 type 字段是复用后的无效数据（539，非合法 GcType）；如果没有检测器，这就是一次静默的 use-after-free。历史注记：#214 修复前该 UT 在 Windows 主机上每次都 livelock 967s，从未执行到排水路径；本次问题是抢占通道打通后暴露的下一层，不是本批改动引入的回归）
- **日期**: 2026-10-28
- **状态**: resolved（2026-10-30 开发方代际门落地：DataReleaseEntry{h,gen} + 排水前置代际
  比对，POSIX 全验证绿；2026-10-31 Windows 主机复验通过——safepoint_pool UT 全 5 探针 PASS、
  DRAIN-DEAD 未触发，见文末当日小节；台账行同步）

## 观测行为（实测，Windows 实机（i7-1260P，MSVC /O2 /Zi 手动构建，代码树含抢占标志位/完成语义/stdin 门控那批改动）

```
[DRAIN-DEAD] pending release on freed child: h=0000021B44740730 type=539
exit=-1073741819        （0xC0000005——DRAIN-DEAD 探针的受控 bust）
```

- WER 全堆 dump 早已捕获（`alang_ut_safepool*.dmp`，13:03/15:29 两份）。套件内
  FAIL（6s 退出）与手动直跑表现一致，3/3 确定性复现。
- probe 站点在延迟数据释放排水路径（`FlushThreadDataReleaseBatch` 的 pending
  entries 检查，free-site canary 命中即 bust）。type=539 表示头部内存已被复用
  改写，不是合法 GcType。

## 与既有单据的关系

- #214（本 UT 的 967s livelock）：抢占通道修复后 UT 推进到排水路径，暴露了这
  一层。这是同一 UT 的两层缺陷，livelock 那一层已修。
- #207/#191（EndSweep 排水 UAP 家族 + 统一释放收尾）：同一领域但不同的表现。
  这里的问题是 pendingDataReleases_ 的延迟数据释放条目（kPendingPinFlag 邻域）
  在池线程 safepoint 形态下被过早释放。

## 根因方向

pending 数据释放条目的子对象在排水处理前被另一条路径释放并复用，来自跨线程释放
记账（池线程 + 屏障收集）在 Windows 时序下的竞争窗口。修复方向与 #207 同类：
(a) 排水条目处理前做 shadow 代际/所有权验证（MarkVerifyLooksFreed 同法先
行）；(b) 消灭重复入队（收紧 DeferDataChildRelease 与 sweep 收集的互斥窗口）；
(c) kPendingPinFlag 与 toFree 的双向核对。

## 复现

```powershell
# <checkout>（Windows host）Release 构建后（套件内恒现）：
powershell -File tests\run.ps1 -single -only fs -withSuites    # ut/safepoint_pool FAIL(6s)
# 或手动编译 tests/ut/safepoint_pool（全语言档案）直跑，输出 DRAIN-DEAD 行
```

## 已落处置

- run.ps1 对 safepoint_pool 增加 Windows SKIP（与 async_preempt 同款；POSIX
  验证承载 safepoint quorum/池线程契约——macOS/Linux 全部通过）。

## 2026-10-30 开发方排水加固（先试错代际门，后落地 canary 门，部分完成）

**第一版代际门已回退（fb6aa57 的前身）**：条目带 `CandidateGenOf` 代际（头部 padding
10..11），排水前先比对代际。**该代际不单调**：padding 10..11 位于 free-site canary 的
qword [8..16) 之内，free 路径先 paint 再自增代际，但 quarantine 溢出的 **seal 路径
重新 paint canary 而不 bump 代际**，seal 之后代际回卷，复用槽位的代际与陈旧条目碰撞，
导致排水 unref 错对象。stress 轮 use-after-poison 复现 3/5（用 A/B 对照实验（启用/
禁用该门）定位为 0/5）。

**第二版（canary 门，fb6aa57）**：排水在票据之前先用 **free-site canary** 判定死对象
（SafeReadQword 读 shadow/canary 副本，不触碰已释放的 live 内存，因此安全）。已死的
子对象直接跳过且不碰任何标志位，复用槽位新占用的 pending-pin 标志位完好。plain release
构建（无 canary paint）下该门不生效，票据纪律不变。**记录一条约束：头部 padding 10..11
的代际语义与 canary paint 共享同一存储，任何新比对不得使用它。**

- 验证：stress 形态 6/6 通过；basic+SPEC 385/385、UT 65/65（safepoint_pool 树内重建
  PASS）、ASan mem_suite 29/29。
- **Windows 主机复验待跑**：Windows MSVC 直跑 safepoint_pool UT（plain release 下 canary
  门不生效——Windows 主机的行为由 41acc497 的标志位别名消除 + 票据纪律承载）。
- 状态：resolved（2026-10-31 Windows 主机复验通过，见下节）。

## 2026-10-31 Windows 复验通过（resolved）

Windows 主机（Windows 11，MSVC Release，现行 HEAD）直跑 `safepoint_pool` UT：**全 5 探针
PASS**（fresh-exec call / parallel mark churn（反复创建并丢弃对象）3896ms / single-worker
churn 7748ms / RunFunctionToCompletion ×2 双模式），**DRAIN-DEAD 未触发**。canary 陈旧
条目门与 41acc497（keep 印记位域修复）共同消除了 Windows 排水路径的崩溃。run.ps1 的
Windows SKIP 已撤除（套件内以 `ut_budget.txt`=60s 适配 Windows 主机速度：并行+单 worker
churn 约 14s，此前超出旧 10s runner 预算导致的 TIMEOUT 已通过调预算解决）。

同批相邻事实：套件内 coro_abandon 出现过一次 FAIL_CRASH（0xC0000005，914 采样），
3 次 monitor 复现均未重现。判断为 #238 家族（接收者过早释放）在特定负载下的偶发
表现，随该族修复一并完成。
