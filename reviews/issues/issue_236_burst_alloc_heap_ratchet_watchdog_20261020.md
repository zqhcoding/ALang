#236 — [gc/sysmon] 突发大量分配（burst）的堆棘轮使 GC sweep 停摆并触发 watchdog abort

- 类别：VM / GC 策略与 watchdog 交互
- 风险：高（正常大文件预览可杀死整个进程）
- 日期：2026-10-20
- 状态：resolved（2026-11-03 审计方验收通过：守卫 test_gc_burst_threshold_cap 直接运行通过，Release 双轮，A/B 新旧版本对比；状态行 2026-11-16 审计对齐）

## 观测行为（实测）

FA 预览 57MB 文本文件（`big_error_log.txt`，568192 行，wrap 开启）时进程
卡死、CPU ~195%、RSS 6.2GB，随后 watchdog 以 "VM thread heartbeat stall"
SIGABRT（`al_crash_20261019T111107Z_93681.log`）。崩溃栈：VM 主线程位于
`RunCoroUntilDone → MnEnterSafepointIfRequested → GcCollector::Collect →
SweepPhase`（该轮 collect in-flight 32.3s），9 个 worker 全部停在 safepoint
屏障的 `cv.wait`；事件环显示 1s 周期计时器停摆（stale timer 为继发症状）。

最小化复现（连续 3 次的 wrap 映射全量重建，`AL_JIT=0` +
`AL_CO_SCHED_STRESS=on`，ASan Debug 构建）稳定复现同签名：

```
# 场景：外层 while 遍历 ~568K 行，每行一次原生 WrapLineStarts(line, width)
# 调用 + 每段一次 {"line","start"} map append（即 CodeWidget::_EnsureWrap
# 的分配形态），连续 3 遍、每遍丢弃旧映射。
[GCSTATS] live=568237  ... slabPages=3952     # 轮 1：行字符串
[GCSTATS] live=1394211 ... slabPages=8636     # 轮 2：rowMap 增长（合法）
[GCSTATS] live=3420809 ... slabPages=19272    # 轮 3：合法 live ~3.4M
watchdog: stall detected (30141 ms) -> async preempt round 1..4
Reason: VM thread heartbeat stall -> SIGABRT    # 峰值 RSS 4.53GB
```

## 根因

1. **自适应阈值棘轮（阈值只升不降）**：触发器按分配计数（`allocCount_ >= gcThreshold_`），
   `AdjustThreshold()` 每轮以 `liveCount x growthFactor_(2.0)` 重置阈值。
   持续 burst 期间合法 live 增长到 ~3.4M 对象后，每轮允许累积 ~6.8M 垃圾
   才触发回收 → 堆内存棘轮式增长到多 GB（57MB 文件 → 6GB RSS）。
2. **sweep 停摆被误判为卡死**：collect 由最后到达 quorum 的执行器（VM 主线程）
   在 safepoint 屏障内运行，其余执行器全部停车，心跳停摆是设计使然。
   SIGURG 抢占无法打断 sweep 的 C++ 区域（没有可中断的轮询点），升级 4 轮后
   `DumpAndAbort`。watchdog 不感知 GC 进度，"慢 sweep" 被当作 "卡死"。
3. 附带：`SysmonPoll` 的 safepoint nudge 探针在 collect 进行期间仍按
   `gcPendingFlag_`（round 结束才清）判定并上报，把 sweep 本身误报为
   "GC safepoint unreached for N ms"。
4. 附带：`static_cast<int>(liveCount * growthFactor_)` 在大 growthFactor
   下可 int 溢出（未定义行为）。

排除项：协程恢复重放（精确计数不变量全绿）、temp-root/引用泄漏
（GCSTATS live 与构造严格吻合）、FA 重复加载（`Load` 守卫命中）。

## 修复

- `AdjustThreshold()`：自适应阈值钳制在 `AL_GC_MAX_THRESHOLD`（默认 4M
  对象；`AL_GC_THRESHOLD` 固定模式不受影响）；先钳制再转 int，同时修掉溢出问题。
- sysmon 心跳检查加入 GC 感知：collect in-flight 期间以 collector 进度
  计数器（mark drain / sweep walk / free loop 每 1024 对象一 tick）替代
  心跳判据。collect 推进中则无限期等待，计数器冻结 120s 判定为 wedge（卡死）并 abort。
- nudge 探针在 collect in-flight 期间不再上报。

## 验证

- 修复前：复现螺旋 3 次运行均以同签名 abort（exit 134，RSS 4.53GB）。
- 修复后：同螺旋完整通过（exit 0，行数精确 1511477×3，RSS 4.27GB）；
  `AL_GC_MAX_THRESHOLD=1000000` 下每轮 freed 恒定 136606、页数有界
  （3952→17844），验证 env 覆盖与钳制生效。
- 57MB 单次加载（FA 真实形态）：精确计数 PASS，RSS 2.51GB 与修复前持平。
- `AL_GC_THRESHOLD=1`（固定模式）churn ×3 PASS：cap 不影响固定模式。
- 套件级回归：`tests/gc/test_gc_burst_threshold_cap.al`（ratchet pin env + 精确计数，
  15.8s）。全尺寸用例的红/绿结果在套件外验证（上列数字）。

## 复现命令

```sh
# ASan Debug 构建；fixture 为 ~57-150MB / ~568K 行日志文本
# 循环体即 _EnsureWrap 形态（原生 per-line 分段 + 每段 map append）
AL_CO_SCHED_STRESS=on AL_JIT=0 AL_GC_STATS=1 \
AL_MODULE_PATH=../atui/native/lib ASAN_OPTIONS=poison_history_size=1024 \
output/bin/al <burst-spiral-scenario.al>
```
