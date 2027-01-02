# issue_602: 受治理运行在 Windows 上启动的子进程丢失 SystemDrive，外壳组件在工作目录下写出名为 %SystemDrive% 的目录

- **类别**: 运行时 / 子进程环境（`modules/common/process_options.h` 的 `IsPlatformRequiredEnv` 与 `KeepPlatformRequiredEnv`）
- **风险**: 低（受治理运行启动的 Windows 子进程环境中没有 `SystemDrive`；加载 Windows 外壳组件的子进程把 ProgramData 的位置
  解析成字面文本 `%SystemDrive%\ProgramData`，在当前目录下创建该目录。仓库全量套件运行后工作树根目录多出未跟踪目录，污染工作区）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方在 Windows 构建主机上发现并修复，待审计方验收）

## 现象（Windows 构建主机，release 构建）

运行单元测试 `tests/ut/sandbox_display`（显示探针在沙箱子进程中加载 user32）之后，仓库根目录出现未跟踪目录
`%SystemDrive%\ProgramData\Microsoft\Windows\Caches`，内含 `cversions.2.db` 与两个缓存数据库文件。

受治理运行（`--permission --allow-run`）的子进程环境里只有平台必需变量 `SystemRoot` 与 `env.read` 规则放行的变量。
守卫 `tests/os/test_os_child_platform_env.al` 在修复前判负：

```
AssertionError: a governed child lost SystemDrive: ...
SYSTEMROOT-PRESENTSYSTEMDRIVE-ABSENTENV-PROBE-DONE
```

`os.spawnProcess` 与 shell 命令两条子进程路径的结果相同。

## 根因

`IsPlatformRequiredEnv` 只把 `SystemRoot` 列为平台必需变量。Windows 外壳组件由 `SystemDrive` 推导 ProgramData 的位置；
变量缺失时注册表中的可扩展路径保持字面形式，目录被创建在相对路径下。

## 修复内容

`modules/common/process_options.h`：`IsPlatformRequiredEnv` 在 Windows 上把 `SystemDrive` 与 `SystemRoot` 同等列为平台必需
变量；`KeepPlatformRequiredEnv`（`clearEnv=true` 时重建子进程环境）按同一清单补入。SPEC 中英文的受限进程创建条目写入
平台必需变量清单与豁免规则。

## 复现测试用例

`tests/os/test_os_child_platform_env.al`（夹具 `child_platform_env_parent.al`、`child_platform_env_probe.al`；修复前在
Windows 上判负，非 Windows 平台输出 SKIP）。

## 验收标准

1. 守卫在 Windows 构建主机上通过。
2. `tests/os` 类目在三个平台上通过。
