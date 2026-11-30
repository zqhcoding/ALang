# Issue #353: [os·致命] os.kill 的 pid 以 int64 校验后截断 32 位传内核：可广播杀同用户全部进程；pid 0 未拒

- **分类**: os 模块（进程安全）
- **风险**: 致命（`os.kill(4294967295)` 实为 `kill(-1)`：向同用户全部可信号进程广播；`os.kill(4294967296)` 实为 `kill(0)`：杀调用者整个进程组，含解释器自身与其子进程）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证；P1 批次）

## 现象

`OsKill`（`os_adapter.cc`）以 int64 校验 `pid < 0 && pid != -1` 后 `kill(static_cast<pid_t>(pid), static_cast<int>(sig))`：2^32 截断为 0、2^32-1 截断为 -1、2^31 截断为 INT_MIN（恰是校验想拒绝的形态）。signal 同样截断（`os.kill(pid, 4294967305)` 发信号 9）。pid 0 通过两层检查直达内核（进程组广播）。错误文案还引导"negative 时用 -1"，而 -1 是全用户广播而非进程组语义。门控层对 kill 仅查 spawn 开关（`capability.cc`），kill(0)/kill(-1) 在 `--permission --allow-run` 下放行。

## 影响

整数拼写误差即升级为对机器上其他进程的信号广播；门控未提供二次防线。

## 根因方向

int64 → pid_t/int 的窄化转换无范围检查；pid 0 与负 pid 的语义未按设计安全计划收口。

## 修复方向

pid 与 signal 超出 [INT32_MIN, INT32_MAX] 即 ValueError；拒绝 pid 0（ValueError，文案说明进程组语义不可用）；负 pid 全部拒绝（含 -1，除非后续显式设计广播能力）；门控对 kill 增加目标裁决（拒绝 0/-1/自身 pid 的信号发送，信号 0 探测除外）。守卫：三个越界值 + pid 0 用信号 0 探针断言 ValueError，绝不发真信号。
