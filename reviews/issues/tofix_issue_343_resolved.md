# tofix_issue_343: fs.stat 的 mtime/ctime/atime 只有整秒精度

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_fs_stat_mtime_fractional.al 直跑 PASS）
- **根因**: `FsStat` 直接用 `st.st_mtime`/`st.st_ctime`/`st.st_atime` 组装三个时间
  字段，这些字段是整秒的 `time_t`；亚秒部分在 `st_mtim.tv_nsec`（Linux）或
  `st_mtimespec.tv_nsec`（macOS）里，Windows 的 `_wstat` 同样只给整秒。规格承诺
  `mtime` 为含小数的 Unix 秒，而同一秒内的两次写入得到相同时间戳，按毫秒比较的
  增量同步会把第二次写入当作未变化。
- **修复**（`modules/fs/fs_adapter.cc`）:
  1. `PlatformFileInfo` 增加 `timesValid` 以及 creation/access/write 的纳秒字段。
     `PlatformFileInfoOf` 把 Win32 FILETIME 的 100 纳秒计数拆成 Unix 秒和纳秒余数，
     并补读 `ftLastWriteTime`。
  2. 新增 `UnixSecondsOf(sec, nsec)`，把整秒与纳秒余数合成浮点 Unix 秒。
  3. `StatTimesToScalars` 增加 ctime 的秒/纳秒输出（macOS `st_ctimespec`，Linux
     `st_ctim`）；`copyFile` 的 preserveMeta 两处调用补齐参数，保留时间戳的行为不变。
  4. `FsStat` 改用上述时间源填充 `mtime`/`ctime`/`atime`：POSIX 走
     `StatTimesToScalars`，Windows 走 `PlatformFileInfoOf`（`GetFileAttributesExW`
     失败时 `mtime` 回退 `st.st_mtime`）。
  5. `SPEC_en.md` 与 `SPEC_zh.md` 的 ctime/atime 字段行补充“fractional / 含小数”，
     与 mtime 行一致。
- **守卫**: `tests/fs/test_fs_stat_mtime_fractional.al`（原 RED，转绿）：新写入文件的
  `mtime` 带小数部分，相隔 200 毫秒的两次写入得到不同 `mtime`。
- **验证**:
  - 守卫直跑 rc=0，输出 `fs.stat mtime precision ok`。
  - `bash tests/run.sh --only fs`：三轮各 43 项全绿，包含 `test_fs_meta_links.al`、
    `test_fs_new_interfaces.al` 与 `test_fs_realpath_stat.al`。
  - `output/bin/al tests/SPEC/16_stdlib_modules/7_fs/test_fs_copyfile_preserve_meta.al`
    rc=0：preserveMeta 在纳秒精度下仍保留源文件的 `mtime`。
  - clang-format 23.1.1 检查干净。
  - 本机验证在 macOS arm64 上完成；Windows 分支只做代码审读（FILETIME 的秒与
    纳秒拆分），未在 Windows 实机运行。
- **验收门槛**: `fs.stat` 的 `mtime`/`ctime`/`atime` 都带亚秒部分；POSIX 上
  `copyFile` preserveMeta 的 `mtime` 等值断言保持成立。
