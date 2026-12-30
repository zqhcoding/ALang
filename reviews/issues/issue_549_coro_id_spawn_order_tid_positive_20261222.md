# Issue #549: [vm·中] 协程调度 id 首片分配不满足"主协程为 1"，sys.tid 返回负整数

- 类别：vm（协程调度 id 分配 / sys 模块 id 面）
- 风险：中（SPEC §23 函数表钉定的值契约在并行调度下不成立；sys.tid 在 macOS 上为负）
- 日期：2026-12-22
- 状态：tofix（2026-12-30 开发方补齐文档阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收）

## 现象（实测）

1. `tests/sys/test_sys_ids.al` 在 Linux 主机套件中约 1/6 概率失败
   （`main == 1` 断言，单跑直跑 6 次出现 1 次；macOS 偶发同型）。SPEC §23
   函数表写明 `sys.coroId()`"主协程为 1，派发顺序递增"。实现把 id 分配放在
   协程的首个时间片（`RunCoroSlice` 入口 `logCoroId == 0` 时取序号），并行
   调度下哪个协程先被 worker 切片哪个拿 1，主协程可能拿到 2。
2. 同一守卫的 `sys.tid() > 0` 在 macOS 上确定性失败：实现返回 64 位全量
   `std::hash<std::thread::id>`，其值高位为 1 时按 int64 读为负
   （实测 -5101082301886886428）。原生 logger 的 Full 格式行使用的是同一
   哈希的 32 位截断（恒正）。

## 修复

- id 分配移到创建时：主协程（`VM::Run` 的 mainCoro）与两个 spawn 站点
  （`spawn.cc` 的函数式与栈式 spawn）创建即取号，主协程先于任何 spawn 存在
  故恒为 1；首个时间片的分配保留为 eval/生成器帧的兜底。原先借 `logCoroId
  == 0` 充当"未派发"标记的两处改用新增的 `dispatchedOnce` 标志
  （取消先于首派发的延迟交付、sysmon 普查跳过），修复中间版用 READY 状态
  判据曾把强醒后的再切片误判为首派发，导致 coScope 超时取消路径的迟发故障
  逃逸（`tests/SPEC/14_coroutine/13_sync_structured/test_coscope.al` 转红
  即该中间版触发，随本修复一并消除）。
- `sys.tid()`（`ApiGetThreadId`）改回与 logger 相同的 32 位截断，全部取值
  为正且与日志行一致。

## 守卫

`tests/sys/test_sys_ids.al`（审计方守卫，未改动）：修复前在 Linux 上
1/6 失败、macOS 上 tid 断言确定性失败；修复后直跑、单 worker、stress 三种
环境均 PASS。取消先于首派发守卫与 coScope 守卫同时保持绿。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- `test_sys_ids.al` 直跑 6 次 + 单 worker + stress 均 rc=0；tid 实测
  1375735268。
- `test_coscope.al` 直跑 5 次全过（修复前中间版 5 次全红）。
- `test_co_cancel_before_first_dispatch.al` 默认/stress/单 worker 全过。
