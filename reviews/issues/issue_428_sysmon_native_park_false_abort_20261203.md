# Issue #428: [sysmon·中] 看门狗 quiescent 检查误杀 native 阻塞协程(long-run 服务器进程 30 秒即被中止)

- **分类**: vm/sysmon 看门狗(watchdog 误报)
- **风险**: 中(合法长驻进程——http 服务器等——在无 AL_VM_WATCHDOG=off 保护时,空闲 30 秒被看门狗以"挂死"名义 abort;SPEC run.sh 之外的任何启动路径都受影响)
- **日期**: 2026-12-03
- **状态**: resolved(2026-12-03 修复;修复提交随本票落库)

## 现象

`tests/SPEC/support/delay_server.al` 手动启动(不带端口参数、不带 `AL_VM_WATCHDOG=off`)后空闲运行,30 秒后被 sysmon 中止。崩溃转储(`al_watchdog_dump_35621.log`,2026-12-03T02:09:47Z)关键证据:

- Reason: `quiescent blocking pump: no coroutine progress for 30s and nothing armed on the event loop`
- 协程状态:`id=1 state=WAITING ... nativeCtx=0xae8c03080`(blocked in native module)——唯一协程 park 在 http `serve()` 原生循环里,这是服务进程的合法形态;
- 事件环:25ms 周期的 kick timer 持续 set/fire(tag=3/tag=2 对,id 2105→2128 连续),心跳因此始终新鲜,泵入口时刻除 kick timer 外无任何 armed 对象,quiescent 连续窗口持续累积;
- run.sh:65 对 delay_server 的受保护启动(`AL_VM_WATCHDOG=off` + 显式端口)之外,本次进程两条保护都没有。

## 根因

`SysMon::RunHangChecks` 的 quiescent-pump 检查(sysmon.cc)把"泵常驻 + 30 秒无协程进度 + 入口无 armed 对象"判为挂死。该签名对"一次性唤醒丢失/应用层死锁"是精确的,但**没有 native 等待豁免**:协程经 `CoroBlockWithCleanup` park 进模块自己的原生循环(http serve、pty 读)时,VM 事件循环看不到模块侧进度,泵天然 quiescent——这是合法长驻进程,不是挂死。心跳停摆检查有 registered native wait(`nativeWaitDepth_`)豁免,quiescent 检查没有对应机制。

## 修复方案

- `VM::HasWrappedNativeParkWaiting()`(lock.cc,声明 vm.h):在 `parkedCorosMutex_` 下扫描 parked-native 注册表,存在 `state == CORO_WAITING && coroNativeContextWrapped && coroNativeContext != nullptr` 的帧即真。wrapped entry 只由 `ApiCoroBlockWithCleanup/2` 创建、`CoroUnblock` 唤醒时解包删除,所以该谓词精确命中"模块独立循环驱动的 park";普通 VM park(channel recv / timer / stdin / wg.wait)不包 context,仍受检查约束。注册表帧有 GcRef pin,sysmon 线程扫描生命周期安全。
- `SysMon::RunHangChecks` quiescent 分支 abort 前:若 `vm_->HasWrappedNativeParkWaiting()` 为真,清零 `quiescentSinceMs_` 并跳过本轮 abort(native park 结束后窗口重新起算;存活于 park 之上的真挂死在新窗口到期时仍会中止,VM timer 唤醒丢失仍由 stale-timer 检查覆盖)。
- 不放宽 `HasParkedNativeCoroWaiting`(它对所有 CoroBlock park 都为真,会把纯 VM 死锁也豁免——首次实现犯过这个错,`tests/watchdog/test_watchdog_hang_channel_deadlock.al` 因此 60 秒 TIMEOUT,收窄后恢复)。

## 守卫

- `tests/watchdog/test_watchdog_native_park_survives.al`:子进程(`wd_native_park_serve.al`)唯一协程 park 在 http serve 原生循环、事件循环全空,父进程以 `AL_VM_WATCHDOG_TIMEOUT=2` 注入环境并断言子进程存活超过 5 秒后 kill;Windows 平台按 SKIP 约定跳过(os.kill 不支持)。
- 修复前红:子进程 2 秒被 quiescent-pump 检查中止,守卫断言 `native-parked serve process was killed by the watchdog` 触发;修复后绿。
- 回归:`tests/run.sh --fresh --only watchdog` 7 例 × 3 轮全绿(含三个 by-design 挂死用例仍按时 abort);`--fresh --only coroutine,http` 228 例 × 4 轮全绿。

## 复现命令

```bash
# 修复前:子进程 2 秒被杀(用修复前构建)
AL_VM_WATCHDOG=on AL_VM_WATCHDOG_TIMEOUT=2 output/bin/al tests/watchdog/wd_native_park_serve.al 19901
# 约 2 秒后输出 "=== ALang Watchdog: Hang Detected === / quiescent blocking pump",进程 SIGABRT
# 修复后:进程持续运行,需手动终止
```
