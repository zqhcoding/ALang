# tofix_issue_178 — Windows 套件四项预存在失败的实机复核（#178）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-27 开发方实机复核通过，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_178_windows_suite_preexisting_failures_20261012.md`

## 说明

立单时的四项失败由 2026-10 之后的各修复批次陆续消除，没有逐一对应的修复提交。本单以
当前树的实机复核作为验收材料。

## 验证（2026-12-27，Windows 主机，树 d14c45487，`tests\run.ps1 -fresh`）

- 主轮：`io/test_stdout_backpressure_pty_reader.al`、`gc/test_gc_slab_trap_churn.al`、
  `watchdog/test_watchdog_pool_wait_kill.al` 均 PASS。
- GC 内存套件：`fs_finalize` 工作负载 PASS，锯齿峰值稳定、增长为 0kB/sample。

## 审计方验收记录（2026-12-30）

本轮没有在 Windows 构建主机上逐项复跑发现单列出的四项用例，维持 tofix。

## 逐项复跑（2026-12-31，Windows 主机，树 `c6ce987e0`，release 构建）

- `gc/test_gc_slab_trap_churn.al`，环境 `AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1`：`PASS test_gc_slab_trap_churn (seen=300)`，
  退出码 0。
- `io/test_stdout_backpressure_pty_reader.al`：输出 `SKIP (POSIX-only)`，退出码 0。该守卫按设计只在 POSIX 上运行，Windows
  上的覆盖由 `tests/io` 的其余管道 stdin 用例承担。
- `watchdog/test_watchdog_pool_wait_kill.al`：输出 `timer leg ok` 与 `os.system rc=0`，退出码 0。
- `gc/mem_suite` 的 `fs_finalize` 工作负载：同一主机树 `1002ebcdd` 的全量套件主轮中 `gc/mem_suite` 判定 PASS
  （用时 1062 秒）。

## 审计方验收记录（2027-01-02）

在 Windows x64 构建主机上逐项复跑发现单列出的四项用例，树 `4a01c033d`，2027-01-02：

- `gc/test_gc_slab_trap_churn.al`，环境 `AL_SLAB_TRAP=1 AL_GC_THRESHOLD=1`：`PASS test_gc_slab_trap_churn (seen=300)`，退出码 0。
- `io/test_stdout_backpressure_pty_reader.al`：`SKIP (POSIX-only)`，退出码 0；该守卫按设计只在 POSIX 上运行。
- `watchdog/test_watchdog_pool_wait_kill.al`：输出 `timer leg ok` 与 `os.system rc=0`，退出码 0。
- `gc/mem_suite` 的 `fs_finalize` 工作负载：同一主机的全量套件里 GC 内存套件两次判定 PASS，`fs_finalize` 的常驻内存斜率为负
  （-0.05 kB/样本与 -0.16 kB/样本）。

12-30 验收不通过的原因（没有在 Windows 构建主机上逐项复跑）已消除。
