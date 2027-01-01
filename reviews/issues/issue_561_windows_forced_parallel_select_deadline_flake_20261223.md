# 561 — [协程/低-中] channelSelect 截止期守卫在 Windows Forced-Parallel 轮连续两次翻转判负

- **分类**: 协程（channelSelect 截止期）/ 测试稳定性（Windows 强并行模式）
- **风险**: 低-中（仅 Forced-Parallel 模式轮翻转，main/Single-Worker/Stress 全绿；非确定
  性，但连续两个验证轮同形判负，非一次性噪声）
- **日期**: 2026-12-23
- **状态**: open（取证立案；未修复）

## 现象（实测，Windows 主机）

`tests/coroutine/test_channel_select_fifo_deadline.al` 在连续两个全量验证轮的
Forced-Parallel Round 判负（a1f39fd91 与 4185eecbe 两轮，均仅 Forced-Parallel；main、
Single-Worker、Stress 轮全绿——"fail in one round, pass in another" 翻转形态）。macOS
本地同模式多轮全绿（含 4185eecbe tip 的 597×3 全绿轮）。a1f39fd91 与 4185eecbe 是变基前的
提交，变基后分别对应 eebc04960 与 f42f18009。

## 2026-12-24 复验（Windows 主机，树 `8b577d2a6` 全量验证轮）

该守卫在三个模式轮与 Stress 轮全部通过，本轮未复现。同一轮的 Forced-Parallel 轮有另一个守卫
翻转判负：`tests/gc/test_gc_vm_mechanics_rc.al`，原因是子进程崩溃，另立 #563。本单保持 open，
继续以 Windows 全量轮的 Forced-Parallel 结果观察。

## 同族翻转的后续观察（Windows 模式轮）

- 2026-12-24，树 `0a49aca34` 全量轮：`tests/codec/test_codec_raw_invalid_family.al` 仅
  Single-Worker 轮判负（其余轮全绿）——子进程以 TypeError 退出且失败信息为空，该守卫本身是
  确定性的（无随机变体），翻转机制未定位。
- 2026-12-24，树 `4c0e6b3ef` 全量轮：同一守卫仅 Forced-Parallel 轮判负（第二次出现，翻转
  轮次不同）。同轮 `tests/coroutine/test_co_yieldpark_wedge.al` 仅 Stress 轮判负（计时器闭包
  第 15 轮记录为空，与此前 Stress 翻转画像一致）。
- 2026-12-25，树 `a46b1f375` 发布验证轮（计划任务交互令牌）：`tests/http/
  test_http_post_streaming_stale_wake_reuse.al` 仅 Forced-Parallel 轮判负，其余轮全绿——
  同族单次翻转；-Test 聚焦重跑全绿。注意本轮套件运行于 UAC 过滤令牌（见 #572），安全沙箱
  守卫的同轮判负由令牌能力解释，与本族无关；http 守卫的翻转无令牌相关机制，维持调度翻转
  画像。
- 本单继续作为 Windows 模式轮翻转观察项收集这类单次翻转；连续同轮次复现时另立专单。

具体断言现场在两轮日志的测试段，修复时先取（候选方向：Windows 强并行下 select 等待器
的截止期唤醒精度或 FIFO 交付顺序在池调度下的时序翻转）。

## 复现命令（Windows 主机）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1 -only coroutine -fresh
# Forced-Parallel 轮观察 test_channel_select_fifo_deadline
```

- 2026-12-26，树 `9776adc32` 全量轮（merge 验证，round r4=Stress）：
  `tests/http/test_http_post_streaming_stale_wake_reuse.al` 仅 Stress 轮判负，其余轮全绿——
  同族单次翻转第 4 例（此前 FP×2、Single-Worker×1）。本轮起 Windows 套件的失败现场改由
  `tests/.run_state/failures_r<N>.txt` 捕获（`9776adc32` 落库的输出镜像兜底），断言现场
  可回读；该例的现场在 failures_r4.txt。

## 2027-01-01 复核（Windows 构建主机，当前树）

`tests\run.ps1 -only coroutine -fresh`：主轮 194/194，单 worker 轮 194/194，强制并行轮 193/194，stress 轮 194/194。
`test_channel_select_fifo_deadline.al` 在四轮中都通过。强制并行轮的判负是另一个守卫
`tests/coroutine/test_co_mutex_atomic_contract.al`（`all waiters parked` 断言，第 76 行），断言现场在
`tests/.run_state/failures_r3.txt`。这次的翻转已经定位：守卫用会合之后的 `waiting` 状态确认等待者已停在互斥量上，而会合
唤醒在并行调度下可能被推迟，读到的 `waiting` 是通道发送的停车。根因、实测与修复记录在 #613。本单继续收集其余的
单次翻转。
