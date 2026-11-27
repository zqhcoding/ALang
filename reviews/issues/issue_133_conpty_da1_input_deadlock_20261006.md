# Issue #133: [模块/pty·高] Windows ConPTY 启动时按固定 ~1s 的盲目爆发写 DA1 应答，负载下全部应答被丢弃，子进程输入永久死锁

- **分类**: 原生模块（`modules/pty/pty_adapter_win.cc` ConPTY 启动握手）
- **风险**: **高**（非确定性的完全输入丢失：pty.spawn 启动的交互子进程在 Windows 上可能从启动起
  就收不到任何键盘或鼠标输入，没有错误、没有诊断，表现为 TUI"定格在首帧、按键全部无效"。
  与系统负载强相关。空闲时几乎必然成功，并发或高负载时 8/8 全部失败）
- **日期**: 2026-10-06
- **状态**: resolved（2026-10-10 审计方验收通过：W2 全量三轮 pty_da1 UT、conpty UT 与 pty 类目全部通过，
  tofix 验证配方中的两项验证内容均已覆盖；tofix_issue_133_resolved.md 恢复原命名）
- **发现途径**: 下游 FreeAccess/ATUI e2e（Windows）滚轮与按键用例非确定性失败。按判据规范
  （活性 = 对输入的响应）筛选收敛后，定位到 pty 模块的启动握手窗口。

## 机制（代码现状）

`pty_adapter_win.cc` 自述的关键约束（PtySpawn 内注释，L315 起）：

> ConPTY sends a Device Attributes query (ESC[c) at startup and does not
> deliver input to the child until it receives the DA1 response. A write
> at spawn time is consumed before the child attaches to the pseudo
> console and is ineffective...

即：ConPTY 对输入投递有一道门。在收到终端宿主的 DA1 应答（`ESC[?6c`）之前，
写入 pty 输入管道的按键**不会投递给子进程**；在 ConPTY 就绪前写入的应答会被
当作已"消费"（丢弃），不生效。

而应答的投递实现是 `Da1WriterFunc`（L158-189），其形式是**固定 10 次 × Sleep(100ms) 的盲目爆发**：
既不检测 ConPTY 是否已发出 DA1 查询，也不检测应答是否生效。

```cpp
for (int i = 0; i < 10; ++i) {
    Sleep(100);
    // ... WriteFile(ws->pipe, kDa1, ...)   // ESC[?6c
}
```

从 spawn 起总共只有 **~1 秒的应答窗口**。当 ConPTY 的输入解析器在该窗口结束之后才
就绪时（系统负载高、启动慢），10 次应答全部落在窗口外被丢弃，输入门从此不再打开。

## 实测证据

探测脚本（只使用 stdlib 的 pty，见下）顺序 spawn 8 个独立 pty 会话，每个会话执行：

1. 等应用首帧渲染（轮询输出行）；
2. 检查输出累计流中是否出现 DA1 应答序列 `\x1b[?6c`（`da1query`，健康启动的观测标志）；
3. 注入 `Down` 键，轮询 4s 观察视口是否移动（`inputAlive`，对输入的响应判据）。

两种条件下的结果：

| 条件 | da1query | inputAlive | 结论 |
|---|---|---|---|
| 空闲系统，单发 | 可见 | 8/8 通过 | 握手在 1s 窗口内完成，输入正常 |
| 并发负载（并行跑测试套件时） | **0/8 可见** | **0/8 通过** | 应答窗口全被错过，输入永久死锁 |

另有一致的前兆现象：空闲系统下偶发输入迟滞或丢事件。4 个滚轮刻度的位移实测为
+1/+1/+0/+2 行（非确定性），与"应答恰好赶在窗口边缘落地"的竞争相符。

## 影响范围

- 任何经由 `pty.spawn` 驱动的 Windows 交互式程序（下游 ATUI/FreeAccess 的全部 e2e、
  任何 TUI 应用的自动化测试）在负载环境下会非确定性地把全部输入锁死。并发运行测试套件时
  最严重（实测 8/8），且没有任何错误信号，只表现为"应用对按键无响应"。
- Linux 的 pty 实现没有这道握手，不受影响。这是 Windows ConPTY 适配层独有的时序缺陷。

## 根因方向

1. 盲目爆发不观测 ConPTY 实际发出查询的时机。ConPTY 就绪后会在**输出流**中发出 DA1 查询
  （`ESC[c`）。在输出读路径上检测到该查询后再写应答，才是确定性的握手。
2. 修复方向（按优先级）：
   - **(a) 查询驱动**：输出读路径识别到 `ESC[c` 后立即写一次 `ESC[?6c`，外加有限次数的
     盲目爆发作为保底，防止查询早于读路径就绪。应答窗口不再与负载耦合。
   - (b) 仅拉长爆发窗口（如 30 × 100ms，并延长到首个按键写入为止）。实现便宜，但仍然是
     竞争，不推荐单独采用。

## 复现命令（Windows，与宿主机器相关，无法在仓库内确定性复现，属负载相关的时序缺陷）

```bash
# 1) 探测脚本 probe_da1.al（stdlib only，与下游 harness 同构）：
#    顺序 spawn 8 个 pty 会话（子进程 = 任意长输出 TUI），每会话等首帧 ->
#    记录 acc 中是否含 "\x1b[?6c" -> 注入 Down -> 轮询 4s 看视口行变化 ->
#    打印 da1query / inputAlive。
# 2) 空跑一次：所有会话应 da1query=true, inputAlive=true。
# 3) 同一命令在并发负载下重跑（例如同时跑 tests/run.sh 两轮）：负载重的机器上
#    出现 da1query=false, inputAlive=false 即复现（本机实测 8/8）。
output/bin/al probe_da1.al
```

要点：子进程必须以"对输入的响应"作为活性判据（参考 `tests/pty/test_pty_liveness_key_response.al`
中总结的判据）。输出增长不构成判据（pty 存在流控）。

守卫测试已随修复一并提交：`tests/ut/pty_da1/`（覆盖注册表键控与注销、查询匹配含跨读拆分、
爆发 tick 与取消语义）。修复记录见 `tofix_issue_133_resolved.md`。
