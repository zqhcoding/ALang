# Issue #337: [fs·中高] fs.removeDir 解引用符号链接根：经链接 rmdir 目标目录，违反 SPEC"rmdir 不接受符号链接"

- **分类**: fs 模块（`FsRmdir` 路径解析 × SPEC `removeDir` 边界语义）
- **风险**: 中高（`removeDir` 先 `ResolvePath`（weakly_canonical 跟随链接）再 `rmdir`：`removeDir(<链接到空目录>)` **直接删除链接目标目录**且返回成功——调用方以为摘除了链接，实际删掉了真实目录；与 removeFile/removeTree/rename 已修复的链接语义不一致，是 removeTree 事故（票 332）的同族缺陷）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。`FsRmdir` 在解析前对原始路径做 `PlatformIsSymlink` 探测：链接根一律抛 `NotADirectoryError`（消息提示用 `removeFile` 摘链接），与 SPEC"删除符号链接时 fs.removeDir 会失败（POSIX rmdir 不接受符号链接）；应改用 fs.removeFile"完全一致。回归：`tests/fs/test_fs_remove_dir_symlink.al`；fs 分类全绿）

## 现象

```al
fs.mkDir("/tmp/real_empty")
os.system("ln -sfn /tmp/real_empty /tmp/dirlink")
fs.removeDir("/tmp/dirlink")      # 修复前：成功，且 /tmp/real_empty 被删
# 修复后：抛 NotADirectoryError，/tmp/real_empty 与链接都完好
```

SPEC `fs.removeDir` 边界情形早已写明："删除符号链接时 fs.removeDir 会失败（POSIX rmdir 不接受符号链接）；应改用 fs.removeFile"——实现与规范分叉。

## 影响

- 破坏性误删：与 removeTree 事故同族——"对链接的操作落到目标实体上"。文件管理器或脚本按 POSIX 语义预期失败并回退 `removeFile`，实际却删掉了真实目录。
- 错误类型缺失：调用方无法按 SPEC 捕获 `NotADirectoryError`。

## 根因方向

`FsRmdir` 只有一层 `ResolvePath`，缺少 removeFile 已有的"原始路径链接探测"。树操作/链接语义修复（票 332）覆盖了 removeTree/copyTree/rename，但漏掉了 removeDir 这个同样以目录为对象的入口。

## 修复方向（已落地）

`FsRmdir` 解析前探测原始路径：`PlatformIsSymlink` 命中即抛 `NotADirectoryError`（不解析、不触碰目标）；非链接路径维持原语义（空目录删除、ENOTEMPTY/ENOENT/ENOTDIR/EACCES 分类不变）。

## 复现

```bash
output/bin/al tests/fs/test_fs_remove_dir_symlink.al
```
