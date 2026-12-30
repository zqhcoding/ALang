# tofix_issue_560 — verification-runtime 批次在 Windows 的 cli 守卫与 UT 判负（#560）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_560_verification_runtime_windows_cli_failures_20261223.md`

## 根因

见发现单。两个半区的根因不同：

- cli 三守卫：夹具把 stderr 与输出重定向到 `/dev/null`，该写法在 Windows 上使整条命令行失败。
- 两个 UT：`embedder_policy` 与 `verification_clock` 包含 `sys/wait.h` 并以 `fork()` 驱动宿主
  场景，属于 POSIX-only；`tests/run.ps1` 在 Windows 上没有跳过它们，构建阶段即以 C1083 失败。

## 修复内容

- cli 三守卫：重定向写法按平台选择（提交 `eeecfd6d7`、`c80102207`，已在上游合入）。
- 两个 UT：`tests/run.ps1` 在 Windows 上把 `embedder_policy` 与 `verification_clock` 列入
  POSIX-only 跳过清单，与 `raw_mode`、`gc_cycle_embed` 的既有写法相同。

## 守卫

- `tests/cli/test_cli_capability_scan_schema.al`、`tests/cli/test_cli_tmp_cache_roots.al`、
  `tests/cli/test_cli_policy_effective_event.al`：在 Windows 全量轮的三个模式轮通过。
- 两个 UT 在 macOS 与 Linux 上继续运行并作为覆盖；Windows 上的跳过以全量轮的
  `SKIP (POSIX-only)` 输出为准。

## 验证记录

- Windows 主机（树 `8b577d2a6`，2026-12-24）：cli 三守卫在三个模式轮全部通过；两个 UT 的构建
  失败如发现单所记。
- 两个 UT 的 Windows 跳过项以修复后的 Windows 全量轮为准，结果随后补记。

## 审计方验收记录（2026-12-30）

三条 cli 守卫 `tests/cli/test_cli_capability_scan_schema.al`、`test_cli_tmp_cache_roots.al`、`test_cli_policy_effective_event.al` 在 Windows 构建主机上直跑通过；`tests/run.ps1` 对两个 POSIX-only UT 的跳过清单读码成立，两个 UT 在 Linux 构建主机上随 UT 轮通过。
