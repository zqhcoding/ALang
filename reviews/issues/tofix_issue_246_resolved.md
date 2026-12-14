# tofix_issue_246: fs.removeFile 对符号链接删除的是目标而非链接

- **状态**: tofix（2026-11-02 修复已合入主线，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_246_fs_removefile_symlink_20261102.md`；守卫 `tests/fs/test_fs_remove_symlink.al`

## 定论

`FsRemove` 先 `ResolvePath`（`weakly_canonical` 跟随符号链接解析）再删除
解析后路径，违反 POSIX unlink 语义与 SPEC §12.3.6「删除链接本身」：

- `removeFile(link.txt)` 实删目标文件 `a.txt`（数据丢失）；
- `link → dir` 时目录判断落在解析后的目标上，抛 `IsADirectoryError`
  且什么都不删（链接残留）。

## 修复

`modules/fs/fs_adapter.cc`：

- 新增 `PlatformIsSymlink`（POSIX `lstat`+`S_ISLNK`；Windows
  `GetFileAttributesW`+`FILE_ATTRIBUTE_REPARSE_POINT`，原始路径不解析）；
- `FsRemove` 入口先探原始路径：是符号链接则直接 `PlatformRemove` 链接
  本身（`remove()`/`_wremove` 对链接即 unlink 语义），绝不送入
  `ResolvePath`；悬空链接同路径覆盖；
- 目录判断与错误映射只作用于真实路径（普通文件删除、真实目录
  IsADirectoryError 契约不变）。

## 验证

- 守卫（POSIX，Windows SKIP：链接夹具仅支持 POSIX，适配层分支共享）：
  文件链接删除后目标文件与内容完好、目录链接删除后目标目录完好、
  悬空/普通文件/真实目录契约不变；
- `bash tests/run.sh --only fs --fresh` 双轮 15 用例全部通过。
