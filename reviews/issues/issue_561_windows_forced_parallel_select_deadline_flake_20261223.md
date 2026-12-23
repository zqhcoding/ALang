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
本地同模式多轮全绿（含 4185eecbe tip 的 597×3 全绿轮）。

具体断言现场在两轮日志的测试段，修复时先取（候选方向：Windows 强并行下 select 等待器
的截止期唤醒精度或 FIFO 交付顺序在池调度下的时序翻转）。

## 复现命令（Windows 主机）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1 -only coroutine -fresh
# Forced-Parallel 轮观察 test_channel_select_fifo_deadline
```
