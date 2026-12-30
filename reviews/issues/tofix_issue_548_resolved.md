# tofix_issue_548 — x86_64 SysV 零参回退调用的结果槽覆盖状态字（#548）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_548_jit_fallback_call_status_slot_20261222.md`

## 根因

`TraceCompiler::CompileCallMethodRuntime`（x86 SysV）的调用帧：状态槽在 `[rsp+0x20]`，
argv 从 `[rsp+0x28]` 开始；调用返回后结果槽写在帧尾。argCount==0 时帧尾正好落在状态槽
上——被调方返回的原始 slot 位覆盖 status 双字，调用后 status 检查把返回值位读成失败，
追踪侧退出到循环头，解释器从循环头重放已提交的循环体（一次多余的被调调用 + 一次多余的
累加）。`AL_JITSTATS=1` 显示 guardExits 与多余迭代一一对应；arm64 经寄存器传 status 不受
影响，Win64 的 argv 基址本来就是 0x30 同样不受影响。

## 修复内容

`argvBase` 两个 ABI 统一为 0x30（状态槽之后、argv 之前留出一个槽），结果槽落在死掉的
argv 槽位或 argCount==0 时位于状态槽之上。

## 守卫

`tests/jit/test_jit_fallback_call_no_replay.al`（钉住翻转与不翻转两种形状的精确总量与
调用计数）。

## 验证记录（2026-12-22）

- macOS Rosetta x86_64 修复前：四个负载 10012.5/10021/7271/10522.5、调用数
  3001/3003/3003/3003、guardExits=10；修复后全部精确、guardExits=5、healthyExits=2，
  与 arm64 原生一致。
- Linux 主机（gcc 12.3）修复前同数；修复后守卫直跑 PASS（bundle 验证轮）。
- arm64 原生：jit 类目 89 用例 `--fresh` 7 轮 0 失败。
- 与 #543 发现 1 同属 x86_64 SysV 调用帧编译缺陷家族，站点不同，分立记录。

## 审计方验收记录（2026-12-30）

守卫 `tests/jit/test_jit_fallback_call_no_replay.al` 在 x86_64 Linux 构建主机上直跑通过，arm64 上无回归。
