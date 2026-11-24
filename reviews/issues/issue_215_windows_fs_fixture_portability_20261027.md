# 215 — [测试可移植性] Windows/NTFS 挂载面上测试夹具前提不成立家族（fs.chmod 平台缺口 × scandir 权限可见性）

- **类别**：测试夹具可移植性（#173 家族延续）
- **风险**：低-中（非解释器缺陷；Windows 全量门禁恒定假红，掩盖真回归的可见性）
- **日期**：2026-10-27
- **状态**: resolved（2026-10-29 蓝军验收通过：macOS 正常臂 + 缓存清理双跑绿；状态行 2026-11-16 审计对齐）

## 实测甄别（Windows 实机（i7-1260P，HEAD bece1a11 + 可移植补丁）

| 测试 | 现象 | 甄别 |
|---|---|---|
| `fs/test_fs_iswritable.al` | R1+R2 FAIL：`OSError: chmod is not supported on Windows`（test 自身第 12 行 `fs.chmod(TMP, 0o444)` 平台显式抛出） | **测试体调用 Windows 不支持的 API**——需 Windows skip 分支（与 raw_mode 的 POSIX-only SKIP 对称） |
| `fs/test_fs_scandir_iterate_denied.al` | R1+R2 FAIL（自防 "chmod 0 never became visible" 超时） | **NTFS 权限位前提不成立**——与 Linux 侧 fuseblk(NTFS) 数据盘同根因（探针：fuseblk chmod 0 无效/ext4 生效）；单据 #210 三分法已定案环境性 |
| `pty/test_pty_rawmode_off_on_cycle.al` | 仅 R1 FAIL（R2 单 worker 轮 PASS + 蓝军 solo ×3 全绿，AL_TEST_BIN 置位后） | **调度相关单次 flake**——矩阵自报"Inconsistent verdicts across rounds"，建议常态重跑确认后维持观察（#173 stress flake 同族） |

## 修复方向（测试维护，非解释器）

1. `test_fs_iswritable.al`：Windows 臂 SKIP（fs.chmod 平台缺口是记录在案行为）。
2. `test_fs_scandir_iterate_denied.al`：FS 感知跳过——chmod 后 stat 回读模式不变
   即 SKIP 并注记（fuseblk/NTFS 通吃，Linux 数据盘 + Windows 双面消除）。
3. `test_pty_rawmode_off_on_cycle.al`：矩阵重跑观察；若复现频率 >1/轮次批，按
   #173 stress flake 处理（钉种子/降敏感度）。

## 复现

```powershell
# <checkout>（Windows host）：
output\bin\al.exe tests\fs\test_fs_iswritable.al        # OSError: chmod is not supported on Windows
output\bin\al.exe tests\fs\test_fs_scandir_iterate_denied.al   # "chmod 0 never became visible" 超时
```

## 追加（2026-10-29 蓝军 Windows 主机 run 3 甄别）：取证自足守卫用例使用 POSIX-only shell 语法

`gc/test_gc_forensics_dump_selfsufficiency.al` 在 Windows 双轮恒 FAIL，断言
"self-test must print its dump path, got: "（空）。stderr 实锤三连：

```
'rm' is not recognized as an internal or external command
The syntax of the command is incorrect.
'AL_CRASH_DUMP_SELFTEST' is not recognized as an internal or external command
```

根因（测试体，非解释器）：

1. `os.system("rm -rf '" + dumpDir + "'")` / `os.system("mkdir -p ...")` ——
   cmd.exe 无 rm/mkdir -p（应走 fs API 或平台分支）；
2. `os.popen("AL_CRASH_DUMP_SELFTEST=1 '" + bin + "' --code 'print(1)'", "r")`
   —— `ENV=1 prefix` 是 POSIX shell 语法；cmd 把 `AL_CRASH_DUMP_SELFTEST=1`
   当程序名执行。姊妹用例 test_extern_warning_pins.al 头注已点名此坑
   （"cmd.exe has no ENV=1 prefix syntax"）并用 os.setEnv 绕开。

修复方向：平台分支——Windows 臂 `os.setEnv("AL_CRASH_DUMP_SELFTEST","1")` +
无前缀 popen，清理走 `fs.rmdir`/`fs.unlink` 或 `cmd /c rmdir /s /q`。归入本
家族单（测试维护移交项）；注意该用例另有 Linux 面（dump UUID 段 Mach-O 门，
#223 平台维度已记）。
