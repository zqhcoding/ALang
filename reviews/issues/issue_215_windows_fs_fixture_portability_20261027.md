# 215: [测试可移植性] Windows/NTFS 挂载面上测试夹具前提不成立家族（fs.chmod 平台缺口 × scandir 权限可见性）

- **类别**：测试夹具可移植性（#173 家族延续）
- **风险**：低-中（不是解释器缺陷。Windows 全量验证始终假红，使真回归无法被看到）
- **日期**：2026-10-27
- **状态**: resolved（2026-10-29 审计方验收通过。macOS 正常臂和缓存清理双跑均绿；状态行在 2026-11-16 审计中与实际对齐）

## 实测甄别（Windows 实机，i7-1260P，HEAD bece1a11 + 可移植补丁）

| 测试 | 现象 | 甄别 |
|---|---|---|
| `fs/test_fs_iswritable.al` | R1+R2 FAIL：`OSError: chmod is not supported on Windows`（test 自身第 12 行 `fs.chmod(TMP, 0o444)` 平台显式抛出） | **测试体调用了 Windows 不支持的 API**：需要加 Windows skip 分支（与 raw_mode 的 POSIX-only SKIP 对称） |
| `fs/test_fs_scandir_iterate_denied.al` | R1+R2 FAIL（自防 "chmod 0 never became visible" 超时） | **NTFS 权限位前提不成立**：与 Linux 侧 fuseblk(NTFS) 数据盘同根因（探针：fuseblk 上 chmod 0 无效，ext4 上生效）。单据 #210 的三分法已有结论为环境性问题 |
| `pty/test_pty_rawmode_off_on_cycle.al` | 仅 R1 FAIL（R2 单 worker 轮 PASS + 审计方 solo ×3 全绿，AL_TEST_BIN 置位后） | **调度相关的单次 flake（偶发失败）**：矩阵自报 "Inconsistent verdicts across rounds"。建议常态重跑确认后维持观察（#173 stress flake 同族） |

## 修复方向（测试维护，非解释器）

1. `test_fs_iswritable.al`：Windows 臂 SKIP（fs.chmod 的平台缺口是记录在案的
   行为）。
2. `test_fs_scandir_iterate_denied.al`：按文件系统感知跳过。chmod 之后用 stat
   回读模式，若模式不变即 SKIP 并留下注记。这一分支对 fuseblk/NTFS 通用，能同时
   消除 Linux 数据盘和 Windows 两侧的失败。
3. `test_pty_rawmode_off_on_cycle.al`：矩阵重跑观察；若复现频率 >1/轮次批，按
   #173 stress flake 处理（固定种子、降低敏感度）。

## 复现

```powershell
# <checkout>（Windows host）：
output\bin\al.exe tests\fs\test_fs_iswritable.al        # OSError: chmod is not supported on Windows
output\bin\al.exe tests\fs\test_fs_scandir_iterate_denied.al   # "chmod 0 never became visible" 超时
```

## 追加（2026-10-29 审计方 Windows 主机 run 3 甄别）：forensics（现场排查）自足守卫用例使用了 POSIX-only shell 语法

`gc/test_gc_forensics_dump_selfsufficiency.al` 在 Windows 双轮始终 FAIL，断言
"self-test must print its dump path, got: "（空）。stderr 给出三条确凿错误：

```
'rm' is not recognized as an internal or external command
The syntax of the command is incorrect.
'AL_CRASH_DUMP_SELFTEST' is not recognized as an internal or external command
```

根因（测试体，非解释器）：

1. `os.system("rm -rf '" + dumpDir + "'")` / `os.system("mkdir -p ...")`：
   cmd.exe 没有 rm 和 mkdir -p（应改走 fs API 或做平台分支）；
2. `os.popen("AL_CRASH_DUMP_SELFTEST=1 '" + bin + "' --code 'print(1)'", "r")`：
   `ENV=1 prefix` 是 POSIX shell 语法，cmd 会把 `AL_CRASH_DUMP_SELFTEST=1`
   当作程序名执行。姊妹用例 test_extern_warning_pins.al 的头部注释已点名这个坑
   （"cmd.exe has no ENV=1 prefix syntax"），并用 os.setEnv 绕开。

修复方向：加入平台分支。Windows 臂改用
`os.setEnv("AL_CRASH_DUMP_SELFTEST","1")` 加无前缀 popen，清理走 `fs.rmdir` 或
`fs.unlink` 或 `cmd /c rmdir /s /q`。归入本家族单（测试维护移交项）。注意该用例
另有 Linux 平台侧问题（dump UUID 段 Mach-O 门，#223 平台维度已记）。
