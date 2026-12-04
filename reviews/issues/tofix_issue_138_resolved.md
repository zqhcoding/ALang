# tofix_issue_138: Windows 文件属性（hidden/system）未暴露 + ctime/atime 始终为 0，下游无法实现平台原生隐藏语义

- **根因**: `fs.stat`（fs_adapter.cc）/`fs.scandir` 基于 POSIX `stat` 与
  `std::filesystem`。MSVCRT stat 不携带 `FILE_ATTRIBUTE_*`，且
  `st_ctime/st_atime` 始终为 0；`std::filesystem` 在 Windows 不暴露隐藏/系统属性。
  全模块没有 `GetFileAttributes` 通道。SPEC §12.3.6 字段表与实现一致（能力缺口，
  非规格违背）。下游只能按 unix dot 惯例近似：误判 `.gitignore` 等正常文件，
  同时漏判 `attrib +h` 的真实隐藏文件。
- **修复**（`819ff7ff`，`modules/fs/fs_adapter.cc` + SPEC §12.3.6）:
  新增 `PlatformFileInfoOf(path)`。Windows 下经 `GetFileAttributesExW` 取
  `FILE_ATTRIBUTE_HIDDEN/SYSTEM`，并由 `ftCreationTime/ftLastAccessTime` 填充
  ctime/atime（FILETIME→Unix 秒，1601 基准偏移）；POSIX 下始终返回 false，
  也不改动 stat 时间（`.` 前缀是应用层惯例）。`fs.stat` 增加 `hidden`/`system`
  字段，Windows 下 ctime/atime 走 Win32 时间；`fs.scandir` 逐条携带 `hidden`
  （目录列表因此免去逐条 stat）。`fs.listDir`（纯名字列表）形状不变。
  SPEC §12.3.6 的 stat 字段表、scandir 字段表与概览行同步更新。
- **验证**:
  - 本机（POSIX 侧）: 守卫 `tests/fs/test_fs_platform_file_attrs.al`（字段
    存在性 + 始终为 false 断言）GREEN；fs 类目 26/26，重复 2 轮。
  - win-host 实机（Windows 侧，bundle 经 win-verify 分支验证）: attrib +h 对照
    探针——secret.txt `stat.hidden == true` 且 `system == false`、
    normal.txt 两者 false、`ctime/atime > 1e9`（真实 Unix 秒，不再始终为 0）、
    scandir 逐条 hidden 正确（PASS-138）；fs 类目 26/26；
    聚焦套件 coroutine/class/fs/string 三轮 247+247+153 全绿。
  - win-host 临时分支/探针/bundle 已清理，远端恢复原 HEAD。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 README.md 7.7）
