# tofix_issue_559 — verify-control 的选项键移出能力键表（#559）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_559_verify_control_argp_key_allow_all_collision_20261223.md`

## 根因

见发现单。`--verify-control` 在 argp 选项表中的数值键为 65，与单字符键 `'A'`（allow-all）数值
相同。argp 回调先用能力键表按数值键分发，`--verify-control=stdio` 因此被当作
`--allow-all=stdio` 处理并静默返回，控制服务器永不启动，确定性验证运行无限等待。

## 修复内容

`lang/cli/options.cc`：`verify-control` 的数值键从 65 改为 78，选项表与 switch 分支同步修改。

## 守卫

`tests/time/test_time_virtual_clock.al` 与 `tests/cli/test_cli_verify_deterministic.al`。两者都
依赖控制通道推进虚拟时钟，在 argp 平台上即为守卫。

## 验证记录

- 修复前（Linux 验证主机，2026-12-23）：两个守卫直接运行各 60 秒超时，退出码 124，无输出。
- 修复后（Linux 验证主机，2026-12-24，树 `da2872313`）：两个守卫在全量轮的首个模式轮通过。
- macOS 使用按字符串名分发的解析器，行为不变。

## 审计方验收记录（2026-12-30）

守卫 `tests/cli/test_cli_verify_deterministic.al` 与 `tests/time/test_time_virtual_clock.al` 在 Linux 构建主机上直跑通过；选项键 78 与 77 在选项表中互不冲突。
