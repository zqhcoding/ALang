# Issue #246: [fs/语义] `fs.removeFile` 对符号链接删除的是目标文件而非链接

- **类目**：fs / 语义（POSIX unlink 语义偏离）
- **风险**：高（有数据丢失：删除链接时实际删除的是目标文件；链接指向目录时反而抛 IsADirectoryError）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 审计方验收通过。test_fs_remove_symlink.al 直跑绿，双轮套件绿；状态行在 2026-11-16 审计中与实际对齐）

## 现象（实测）

```bash
ln -s a.txt link.txt
al --code 'import fs
fs.removeFile("link.txt")'
ls          # a.txt 消失，link.txt（悬空）仍在 —— 删除的是目标
```

`link → dir` 时抛 `IsADirectoryError` 且什么都不删。

## 根因方向

`modules/fs/fs_adapter.cc`：`FsRemove` 先经 `ResolvePath()`（`weakly_canonical`
解析符号链接，`:1573`）再删除解析后路径（`:1580`）；目录判断（`:1576`）
同样基于解析后路径。

## 修复方向

删除前先用 `lstat` 检查原始路径：如果是符号链接，就用 `remove()` 删除链接本身，
绝不将待删路径送入 `ResolvePath`。SPEC §12.3.6 的表述（"删除链接本身"）保持不变，
补 `tests/fs/test_fs_remove_symlink.al` 守卫。
