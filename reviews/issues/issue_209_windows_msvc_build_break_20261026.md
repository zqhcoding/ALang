#209 — [可移植性/高] Windows MSVC 构建断裂（HEAD 712e937a）：pthread_self 裸用 ×2 + MnWorkerTrampoline 声明缺失——master 在 Windows 再次不可编译

- **类别**：可移植性（Windows 构建断裂，#74/#170 同型）
- **风险**：**高**（Windows 实机 build.ps1 RC≠0；Windows 面全部验收矩阵被阻塞）
- **日期**：2026-10-26
- **状态**: resolved（2026-11-03 蓝军验收落账：Windows 实机复验 2026-10-27 完成 build.ps1 rc=0；状态行 2026-11-16 审计对齐）

## 观测行为（实测，Win11/MSVC，HEAD 712e937a，build.ps1 全量）

```
FAILED: al
lang\c\vm\core\coro\park.cc(70,79): error C3861: "pthread_self": 找不到标识符
lang\c\vm\core\coro\slice.cc(1573,40): error C3861: "pthread_self": 找不到标识符
lang\c\vm\core\mn\scheduler.cc(196,11): error C2039: "MnWorkerTrampoline": 不是 "lang::vm::VM" 的成员
```

## 根因方向

- `pthread_self` 两处为 10-24/25 批次新落代码（park.cc:70 在原生等待点/BindExec
  sysThread_ 域、slice.cc:1573 在停车窗口附近）未按 #74/#170 先例做 `_WIN32`
  分流（Windows 侧 `BindExec` 本有 `#ifndef _WIN32` 守卫先例可循）。
- `MnWorkerTrampoline`（scheduler.cc:196 调用点）的成员声明疑被某处条件编译
  排除（声明在 `#ifndef _WIN32` 内、调用点在外，或相反）；10-18 `c8d5b077`
  的 worker 退伇名册重构与 10-24 原生等待点批次均在嫌疑窗。
- 最后已知的 Windows 可编译点 ≥ 10-21（并行红方会话当日以 10-21 二进制在 Windows 主机
  作业）；断裂进入窗口 = 10-21 → 10-25 的 park/slice/scheduler 触碰提交。

## 修复判据

Windows 主机 build.ps1 RC=0；随后恢复被阻塞的 Windows 面矩阵（#141 金丝雀 / #172 / #176
fs_finalize / #178 四项 / #183 / #192 worker 栈 / #173(c) / #196 stress_heavy 复测）。

## 复现

```powershell
# Windows 实机（<checkout> 为 Windows 主机仓根）：
powershell -ExecutionPolicy Bypass -File build.ps1
# 预期 rc≠0，错误如上；现场日志：<checkout>\build_blue.log（蓝军会话留存）
```

## 关联

- #170（同型先例：三处 POSIX 专属代码致 MSVC 三连断，`1ff8d2f` 修复）
- 阻塞面：#141/#172/#176/#178/#183/#192/#173/#179/#196 的 Windows 臂全部待此修复
