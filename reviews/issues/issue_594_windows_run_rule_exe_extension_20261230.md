# issue_594: Windows 上可执行名称规则不接受带 .exe 的可执行文件

- **类别**: 安全 / 能力门（lang/c/vm/capability.cc 的 CheckSpawn）
- **风险**: 中（Windows 上按名称给出的 `--allow-run` 规则对系统自带的可执行文件与 shell 全部失效：被拒绝的
  调用抛 `CapabilityError: capability 'run.spawn' denied`，受治理的进程创建与显式 shell 选项无法使用）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Windows 构建主机的全量套件中发现并修复，待审计方验收）

## 现象（Windows 构建主机，release 构建，树 49fbff40）

全量套件主轮两项失败：

- `tests/os/test_os_group_reclaim.al`：`the governed spawner failed; rc=1`。直接运行夹具：

```
output\bin\al.exe --permission --allow-run=sh --allow-run=cmd tests\os\group_reclaim_spawner.al <pidfile>
[AL3001] tests\os\group_reclaim_spawner.al:13:9: CapabilityError: capability 'run.spawn' denied for 'cmd.exe'
```

- `tests/safety/test_safety_spawn_shell_gate.al`：`an admitted shell must run the command (proc): DENIED`。守卫在
  Windows 上用 `--allow-run=echo --allow-run=cmd` 放行 shell，探测脚本仍被拒绝。

## 根因

`CheckSpawn` 把裸名称规则与可执行文件的 basename 做精确比较。POSIX 的 shell 是 `/bin/sh`，basename `sh` 与规则一致；
Windows 的 shell 与系统可执行文件都带 `.exe`，basename `cmd.exe` 与规则 `cmd` 不相等，允许规则不命中。Windows 的可执行
文件名查找本身忽略 `.exe` 扩展名且不区分大小写，规则匹配没有遵循同一规则。

## 修复内容

`lang/c/vm/capability.cc` 新增 `ExecutableNameMatches`：精确相等即匹配；Windows 上再按不区分大小写比较规则名与
规则名加 `.exe`。允许规则与拒绝规则的两处比较都改用它。SPEC 中英文 `--allow-run=<路径|名称>` 条目写入该规则。

## 复现测试用例

`tests/os/test_os_group_reclaim.al`、`tests/safety/test_safety_spawn_shell_gate.al`（均为仓库内既有守卫，修复前在
Windows 上判负）。

## 验收标准

1. 两个守卫在 Windows 构建主机上通过。
2. `tests/cli`、`tests/os`、`tests/safety` 类目在三个平台上通过。
