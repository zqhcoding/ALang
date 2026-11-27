#138 — [fs/能力缺口] Windows 文件属性（hidden/system）未暴露，下游无法实现平台原生隐藏语义

- **分类**：能力缺口（跨平台支持不完整）。SPEC §12.3.6 的 `fs.stat` 字段表与当前实现一致，非规格违背
- **风险**：中（不崩溃、不丢数据，但下游在本机平台上只能按 unix dot 惯例近似，语义错误）
- **日期**：2026-10-07
- **状态**：resolved（2026-10-10 审计方验收通过：W4 attrib +h 对照探针 PASS，结果为 hidden=true/system=false、scandir 携带标志、normal 对照 false；原记录 2026-10-08 修复 `819ff7ff`：fs.stat/scandir 增加 hidden/system 字段（Windows 用 GetFileAttributesExW，POSIX 始终为 false），Windows ctime/atime 由 Win32 文件时间填充；win-host 实机 attrib +h 对照验证通过，SPEC §12.3.6 同步，tests/fs/test_fs_platform_file_attrs.al 守卫 POSIX 侧）
- **来源**：下游 FreeAccess 移交（文件管理器需要平台原生"隐藏文件"判定）

## 观测行为（实测）

Windows 10，`output/bin/al.exe`。对同目录两个 1 字节文件，其一先经 `attrib +h` 置为系统层隐藏：

```
stat(normal): {size: 1, isDir: false, isFile: true, isLink: false, mode: 33206, mtime: 1791376336, ctime: 0, atime: 0}
stat(secret): {size: 1, isDir: false, isFile: true, isLink: false, mode: 33206, mtime: 1791376336, ctime: 0, atime: 0}
scandir: {name: normal.txt, isDir: false, isFile: true, isLink: false, size: 1}
scandir: {name: secret.txt, isDir: false, isFile: true, isLink: false, size: 1}
```

被 `attrib +h` 隐藏的文件与普通文件，其 `fs.stat`/`fs.scandir` 输出完全相同，属性层信息在 ALang 中不可见。附带观测：Windows 下 `ctime`/`atime` 始终为 `0`（`_wstat64`/`_wstat` 的 `st_ctime/st_atime` 未正确填充），一并归入本票修复。

## 源码证据

- `modules/fs/fs_adapter.cc:2115-2149`（`FsStat`）：返回 dict 仅含 `size/isDir/isFile/isLink/mode/mtime/ctime/atime`，数据来自 POSIX `struct stat`（经 `PlatformStat`，Windows 路径走 `_wstat`/`_wstat64`，见 `fs_adapter.cc:55`、`:1757`），MSVCRT stat 不携带 `FILE_ATTRIBUTE_*`。
- `modules/fs/fs_adapter.cc:2212-2264`（`FsScandir`）：`std::filesystem::directory_iterator`，条目仅 `name/isDir/isFile/isLink/size`；`std::filesystem` 在 Windows 上不暴露隐藏/系统属性。
- 全模块无 `GetFileAttributes`/`dwFileAttributes`/`FindFirstFileExW` 引用（grep 证据）。
- SPEC §12.3.6（`A_LANG_SPECIFICATION.md:8329-8340`）字段表与实现一致，且 `mode` 一行已注明"Windows 简化"，属能力缺口而非实现偏差。

## 影响

- 下游（FreeAccess，Windows 为主平台）的"隐藏文件"语义无法平台原生实现：
  - POSIX 的 `.` 前缀惯例被套用到 Windows 后，`.gitignore`、`.clang-format` 等正常工作文件被误判为隐藏；
  - 用户经 `attrib +h` 真实隐藏的文件反而无法识别。
- 摄取/同步/备份类下游同样无法按属性过滤。

## 根因方向

fs 模块 stat/scandir 基于 POSIX `stat` 与 `std::filesystem`，未接入 Win32 属性通道。建议：

1. `fs.stat` 增加 `hidden`（bool）字段；Windows 取 `GetFileAttributesExW`（或 `FindFirstFileExW`）的 `FILE_ATTRIBUTE_HIDDEN`，POSIX 始终为 `false`（dot 惯例是应用层约定，由下游自行判定）；可顺带补 `system`。
2. `fs.scandir` 条目同步携带 `hidden`，避免下游逐条 `stat`（目录列表场景是大头）。
3. Windows 下 `ctime`/`atime` 用 `GetFileAttributesExW` 的 `ftCreationTime/ftLastAccessTime` 填充，不再是固定的 0 值。
4. `A_LANG_SPECIFICATION.md` §12.3.6 同步字段表与用例；`tests/` 下补 fs 属性回归（Windows 特有字段用平台分支断言）。

## 复现命令

```bat
cd /d "%TEMP%"
mkdir fa_alang_probe 2>nul
echo x > fa_alang_probe\normal.txt
echo x > fa_alang_probe\secret.txt
attrib +h fa_alang_probe\secret.txt
> probe.al echo import fs
>>probe.al echo print(fs.stat("%TEMP:\=/%/fa_alang_probe/normal.txt"))
>>probe.al echo print(fs.stat("%TEMP:\=/%/fa_alang_probe/secret.txt"))
al probe.al
del probe.al
:: 预期：hidden 语义上两文件应可区分；实际：两个 dict 完全一致
```
