#209 — [可移植性/高] Windows MSVC 构建断裂（HEAD 712e937a）：pthread_self 直接使用 ×2，MnWorkerTrampoline 声明缺失，master 在 Windows 上再次不可编译

- **类别**：可移植性（Windows 构建断裂，与 #74/#170 属于同一种类型）
- **风险**：高（Windows 实机 build.ps1 的 RC≠0，Windows 侧的全部验收矩阵被阻塞）
- **日期**：2026-10-26
- **状态**: resolved（2026-11-03 审计方验收通过：Windows 实机复验 2026-10-27 完成 build.ps1 rc=0；状态行 2026-11-16 审计对齐）

## 观测行为（实测，Win11/MSVC，HEAD 712e937a，build.ps1 全量）

```
FAILED: al
lang\c\vm\core\coro\park.cc(70,79): error C3861: "pthread_self": 找不到标识符
lang\c\vm\core\coro\slice.cc(1573,40): error C3861: "pthread_self": 找不到标识符
lang\c\vm\core\mn\scheduler.cc(196,11): error C2039: "MnWorkerTrampoline": 不是 "lang::vm::VM" 的成员
```

## 根因方向

- `pthread_self` 的两处调用点是 10-24/25 批次新写入的代码（park.cc:70 在原生等待点和
  BindExec 的 sysThread_ 相关区域，slice.cc:1573 在停车窗口附近），没有按 #74/#170 的
  先例做 `_WIN32` 分流。Windows 侧的 `BindExec` 本来就有 `#ifndef _WIN32` 守卫的先例可参照。
- `MnWorkerTrampoline`（scheduler.cc:196 调用点）的成员声明疑被某处条件编译排除
  （声明在 `#ifndef _WIN32` 内而调用点在外，或者相反）。10-18 的 `c8d5b077` worker
  退役名单重构与 10-24 原生等待点批次都在可疑区间内。
- 最后已知的 Windows 可编译提交点不早于 10-21（并行的开发方会话当天用 10-21 的二进制
  在 Windows 主机上作业）。断裂是在 10-21 到 10-25 之间进入的，对应 park、slice、scheduler
  的提交。

## 修复判据

Windows 主机的 build.ps1 达到 RC=0。随后恢复此前被阻塞的 Windows 侧验收矩阵（#141 金丝雀 / #172 / #176
fs_finalize / #178 四项 / #183 / #192 worker 栈 / #173(c) / #196 stress_heavy 复测）。

## 复现

```powershell
# Windows 实机（<checkout> 为 Windows 主机仓根）：
powershell -ExecutionPolicy Bypass -File build.ps1
# 预期 rc≠0，错误如上；现场日志：<checkout>\build_audit.log（审计方会话留存）
```

## 关联

- #170（同型先例：三处 POSIX 专属代码导致 MSVC 连续三次构建中断，`1ff8d2f` 修复）
- 被本单阻塞的项目：#141/#172/#176/#178/#183/#192/#173/#179/#196 的 Windows 分支全部要等这个修复
