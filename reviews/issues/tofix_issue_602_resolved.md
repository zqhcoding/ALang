# tofix_issue_602 — 受治理运行在 Windows 上启动的子进程保留 SystemDrive（#602）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_602_windows_governed_child_systemdrive_20261231.md`

## 修复内容

- `modules/common/process_options.h`：`IsPlatformRequiredEnv` 在 Windows 上把 `SystemDrive` 与 `SystemRoot` 同等列为平台必需
  变量，受治理运行与 `clearEnv=true` 两条子进程环境路径都经它判定；`KeepPlatformRequiredEnv` 按同一清单补入缺失的变量。
- SPEC 中英文受限进程创建条目：`clearEnv=true` 传递显式映射与平台必需变量（Windows 上为 `SystemRoot` 与 `SystemDrive`），
  平台必需变量不受 `env.read` 规则约束。

## 守卫

`tests/os/test_os_child_platform_env.al`：受治理的父进程经 `os.spawnProcess` 与 shell 命令启动探测脚本，探测脚本通过
shell 的 `set` 列出环境，断言 `SystemRoot` 与 `SystemDrive` 都在子进程环境中。

## 验证记录（2026-12-31）

- Windows x64 构建主机：守卫修复前判负（`SYSTEMROOT-PRESENT`、`SYSTEMDRIVE-ABSENT`），修复后通过。
- macOS arm64：构建通过，守卫输出 SKIP。

## 审计方验收记录（2027-01-02）

Windows x64 构建主机修复前后对照：把 `lang/c/vm/capability.cc` 与 `modules/common/process_options.h` 换回基线提交 `8bbf8df53` 的
版本并增量构建后，`tests/os/test_os_child_platform_env.al` 以退出码 1 判负；换回当前版本重建后通过。该守卫在三平台套件运行的每一轮
通过。
