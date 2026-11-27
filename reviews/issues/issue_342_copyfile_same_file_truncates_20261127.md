# Issue #342: [fs·中高] fs.copyFile 同文件拷贝清空源文件："wb" 先于读取打开目标，自引用复制即数据丢失

- **分类**: fs 模块（`FsCopy` 打开顺序 × 同文件判定缺失）
- **风险**: 中高（`fs.copyFile(f, f)` 或经不同拼写/叶子链接指向同一文件时：实现先以 `"wb"` 打开目标（截断为 0），再从"源"（同一文件）读入——**源文件被静默清空**，且调用返回成功。Python `shutil.copyfile` 抛 `SameFileError`、GNU cp 拒绝 "are the same file"，ALang 既不拒绝也无提示，属静默数据丢失）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。`FsCopy` 在任何打开之前比较解析后的 src/dst：相同即抛 `OSError`（EINVAL，消息含 "same file"，`.path` 为源路径）。弱比较覆盖不同拼写与叶子符号链接（两侧都过 `ResolvePath`）。SPEC §16.7 copyFile 边界同步。回归：`tests/fs/test_fs_copy_file_edges.al` 第 6/6b 段）

## 现象

```al
fs.writeFile("/tmp/x.txt", "payload")
fs.copyFile("/tmp/x.txt", "/tmp/x.txt")     # 修复前：成功返回，/tmp/x.txt 变为空文件
fs.copyFile("/tmp/x.txt", "/tmp/./x.txt")   # 同上：不同拼写同一文件，同样清空
```

顺序根因：`PlatformFopen(resolvedDst, "wb")` 先执行（截断），随后 `fread(resolvedSrc)` 读到 0 字节并写回 0 字节——内容永久丢失。

## 影响

- 静默数据丢失：无异常、无提示，调用方无从察觉。
- 触发面广：备份/同步类脚本中"同路径幂等拷贝"是常见写法。

## 根因方向

打开顺序（先 dst 后 src）与缺失的 same-file 前置判定组合。std 层的 `copy_file` 会拒绝同文件，但实现为了异步化手工实现了读写循环，丢了这层保护。

## 修复方向（已落地）

解析完成后立即比较 `resolvedSrc == resolvedDst`，命中即在打开任何文件前抛 `OSError`（EINVAL）。两侧均经 `ResolvePath`（weakly_canonical + `~` 展开），不同拼写与叶子链接指向同一文件同样命中。

## 复现

```bash
# 修复前：第 6 段断言失败（文件被清空、调用未抛错）
# 修复后：同文件/不同拼写均抛 OSError，内容完好
output/bin/al tests/fs/test_fs_copy_file_edges.al
```
