# Issue #343: [fs·中] fs.stat 的 mtime 只到整秒，规格承诺小数秒

- **分类**: fs 模块（`FsStat` 的 mtime/ctime/atime 精度）
- **风险**: 中（按 mtime 毫秒做增量同步的调用方会在同一秒内的第二次修改上漏检；不损坏文件）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_343_resolved.md`）。原状态记录：tofix（2026-11-30，待审计方验收。`FsStat` 的 `mtime`/`ctime`/`atime` 改为“秒 + 纳秒 / 1e9”的浮点值：POSIX 读 `st_mtim`/`st_ctim`/`st_atim`（macOS 为 `st_*timespec`），Windows 读 `PlatformFileInfoOf` 的 Win32 `ftLastWriteTime`/`ftCreationTime`/`ftLastAccessTime`（`GetFileAttributesExW` 失败时 mtime 回退 `st.st_mtime`）。SPEC 的 ctime/atime 字段行同步注明含小数。回归：`tests/fs/test_fs_stat_mtime_fractional.al`）

## 现象

写入文件后立刻 `fs.stat`，`mtime` 是整数值的 `float`（例如 `1796001411.0`）；相隔 200 毫秒的两次写入得到相同的 `mtime`。规格的 `fs.stat` 字段表写的是 "Unix seconds, fractional"（`SPEC_en.md` `mtime` 行；`SPEC_zh.md` 对应行为"Unix 秒，含小数"）。

```al
fs.writeFile("/tmp/x.txt", "a")
first = fs.stat("/tmp/x.txt")["mtime"]     # 1796001411.0
time.sleep(0.2)
fs.writeFile("/tmp/x.txt", "b")
second = fs.stat("/tmp/x.txt")["mtime"]    # 1796001411.0（与 first 相同）
```

## 影响

下游同步实现按毫秒比较远端文件的修改时间，判断自上次同步以来是否变化。整秒精度下，同一秒内的第二次修改与上一次的时间戳相同，增量扫描会把它当作未变化，漏掉这次同步。`tests/fs/test_fs_new_interfaces.al` 的 touch 用例已经用 `sleep(1.1)` 回避这一精度限制，说明限制在实现侧已被观察到，但规格仍承诺小数秒。

## 根因方向

`FsStat` 用 `st.st_mtime` 组装 `mtime`，该字段是整秒的 `time_t`；小数部分在 `st_mtim.tv_nsec`（Linux）或 `st_mtimespec.tv_nsec`（macOS）。同一文件里已有 `StatTimesToScalars` 读取纳秒，`copyFile` 的 `preserveMeta` 用它保留时间戳，`FsStat` 没有使用。

## 修复方向（已落地）

`FsStat` 的 `mtime`、`ctime`、`atime` 改成 `秒 + 纳秒 / 1e9` 的浮点值：POSIX 从 `StatTimesToScalars` 读取 `st_mtim`/`st_ctim`/`st_atim`（macOS 为 `st_*timespec`），Windows 从 `PlatformFileInfoOf` 的 Win32 文件时间读取整秒和 100 纳秒单位的余数（`GetFileAttributesExW` 失败时 mtime 回退 `st.st_mtime`）。

## 复现

```bash
output/bin/al tests/fs/test_fs_stat_mtime_fractional.al
# 修复后：输出 "fs.stat mtime precision ok"，exit=0
# 修复前：[AL3001] ... AssertionError: fs.stat mtime must carry a fractional second part
```
