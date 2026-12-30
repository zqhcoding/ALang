#544 — [vm/调度] 单执行器形态（AL_CO_MN=0）协作式调度下不阻塞的主协程饿死派生协程

- 类别：VM 协程调度（单执行器形态，`AL_CO_MN=0`）
- 风险：中
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-21 开发方修复，待审计方验收，见 `reviews/issues/tofix_issue_544.md`）

## 观测行为（实测）

单执行器形态（`AL_CO_MN=0`，永不提升的 legacy 逃生门）下，就绪子协程只在主协程
阻塞让出时获得运行；主协程不阻塞的自旋形态里，就绪子协程一个切片都拿不到：

1. 纯 co 子协程 + 主协程轮询 `co time.sleep`：2000ms 预算内子协程从未运行
   （实测输出 `co-child-stuck`，重复 8 次中 7 次失败；COROTRACE 显示整个脚本约
   3ms 跑完退出——主协程的 100 次 `co time.sleep` 全部立即返回，从不阻塞）。
2. 主协程只睡一次（50ms）再退出：子协程同样未运行（`one-sleep-stuck`）。
3. 对照组：主协程 `child.wait()` 阻塞 JOIN —— 子协程正常完成（`join-ok`）。
4. 通道交接同形饥饿：子协程 `ch.send(42)`、主协程 `tryRecv` + `co time.sleep`
   轮询，2000ms 内交接不发生（`ch-poll-stuck`）——通道类目套件在单执行器轮
   通过是因为其主协程阻塞在 `recv` 等阻塞收发上，不是轮询形态。
5. 原生模块 `Spawn`（`SpawnFunctionCoro` 漏斗）的子协程在单执行器形态下从未
   完成（完成回调 3000ms 预算内不触发，连续 3 次 `-1`）；默认形态与
   `AL_CO_MN=2` 急切形态下 3s 内完成。主协程改用 `CoroBlockWithCleanup` 停泊
   后子协程正常完成并恢复（×3 全绿）——阻塞停泊把执行器让给就绪子。
   trace 实测无 finish-coro：就绪队列里的子协程随拆除丢弃。

## 影响

单执行器形态是宿主/测试的合法配置（套件单 worker 轮即用它）。任何
"不阻塞的主协程 + 就绪子协程"形态的程序在该形态下静默饥饿：通道交接、
生成器推进、原生 `Spawn` 的完成回调全部不触发。套件能通过是因为既有测试
使用 join/阻塞收发形态，自旋形态无覆盖。

## 根因（COROTRACE + LOG_V 取证定性）

1. `co time.sleep(10)` 并不停泊调用方：`co` 前缀把 time.sleep(10) 派生为独立协程
   （TimeSleep 在其协程上下文内 CoroBlockWithAbandon 停泊在定时器上），调用方主协程
   **继续执行**。轮询形态实际是「主协程 200 次迭代派生睡眠协程、从不阻塞」的自旋。
2. 单执行器形态是协作式调度：派生协程只在主协程的让出点获得切片——阻塞等待
   （child.wait()、原生 CoroBlock 停泊，实测均正常派发子协程）、或 GC 安全点切主
   协程切片的窗口（轮转泵在主协程切片之间运行 READY 帧）。主协程切片预算生产形态
   无上限（kCoroSliceUnbounded），一个不阻塞的主协程把整个脚本跑完，就绪队列里的
   子协程随拆除丢弃。
3. 四种复现形态全部由此解释：poll 自旋（从不阻塞→子协程饿死）、one-sleep
   （派生睡眠协程后立即打印退出）、join（阻塞→派发 ✓）、spawnWait（CoroBlock 停泊
   →派发 ✓）。并发形态（默认/急切）下派生协程进 worker 池并发执行，无此饥饿。

## 复现命令

```bash
cat > /tmp/co_starve.al <<'EOF'
import time
res = [0]
child = co (function() { res[0] = 42 })()
w = 0
while res[0] == 0 && w < 2000 {
    co time.sleep(10)
    w += 10
}
print(res[0] == 42 ? "co-child-ok" : "co-child-stuck")
EOF
AL_CO_MN=0 output/bin/al /tmp/co_starve.al    # 实测输出 co-child-stuck（约 3ms 跑完，主协程从不阻塞）
output/bin/al /tmp/co_starve.al               # 默认形态输出 co-child-ok
```

对照（JOIN 形态正常）：

```bash
cat > /tmp/co_join.al <<'EOF'
child = co (function() { return 42 })()
v = child.wait()
print(v == 42 ? "join-ok" : "join-stuck")
EOF
AL_CO_MN=0 output/bin/al /tmp/co_join.al      # 实测输出 join-ok
```

原生 `Spawn` 形态的复现与验证细节见
`reviews/issues/tofix_issue_495.md` T4a 探针记录（`spawnWait` 停泊恢复形态
×4 调度形态 ×3 次全绿；轮询形态单执行器下 3/3 失败）。

## 遗留的两个真实问题（保留 open）

- **退出即丢弃**：主协程 DONE 后 drive 循环直接退出，就绪队列里的 fire-and-forget
  协程静默不执行。设计取舍待定（对齐 Go 的 main-exit 杀 goroutine？还是退出前排空
  就绪队列？与 #527 取消投递、coro_abandon 弃置语义、exit handler 顺序有交互面）。
- **MN=0 自旋主协程的让出预算**：生产切片无上限，纯计算主协程在单执行器形态饿死
  全部派生协程。可选方向是给单执行器形态的切片加协作让出预算（改动面覆盖全部
  MN=0 用例的时序，需套件回归确认）。
- SPEC 需要一节写清单执行器形态的协作式语义（子协程的运行窗口 = 主协程让出点）。

## 开发方更正（2026-12-21）

- 上文根因第 2 点"主协程切片预算生产形态无上限"只在指令数维度成立：每个切片有 2ms 的墙上时间预算，不阻塞的自旋主协程会在预算到期时让出切片。
- 饥饿发生在退出时刻：主协程结束后，就绪队列里尚未得到切片的子协程被丢弃。
- "遗留的两个真实问题"已处理：退出即丢弃改为退出规则（可由 `AL_CO_EXIT_DRAIN=0` 关闭）；让出预算由既有的 2ms 时间预算提供，已有守卫；SPEC §14.3 已补充单执行器形态的语义。详见修复单。
