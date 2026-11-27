# Issue #339: [fs·中] fs.copyTree 跟随内部符号链接：可读到源树外内容、链接环路无防护、不拒绝 dst 在 src 内

- **分类**: fs 模块（`FsCopyTree` 依赖 `std::filesystem::copy(recursive)` 的默认链接语义 × 树复制边界）
- **风险**: 中（`std::filesystem::copy` 默认解引用条目：源树内的符号链接会被展开复制——**门控运行中仅授予 src/dst 两棵树的读写，即可经树内链接读到树外内容**（fs.read 逃逸）并写入目标树；自引用链接的树可能无限复制；`dst` 在 `src` 内时也不拒绝，复制自身导致未定义行为）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。`copyTree` 重写为自控递归：默认把内部链接按**链接本身**复制（`copy_symlink`，对齐 `cp -R`/`rsync -a`/Node `fs.cp`/Go `os.CopyFS`），新增第三参数 `followLinks=false`；跟随时按已访问目录 canonical 集合拒绝环路（ELOOP）、悬空链接报 ENOENT；拒绝 `dst` 在 `src` 内；目录/文件权限位随源复制；fifo/socket/设备项跳过。整树字节数在创建目标前预检并计入 `--max-fs-bytes`（票 340）。SPEC §16.7 同步。回归：`tests/fs/test_fs_copy_tree_links.al`；fs 分类全绿）

## 现象

```al
os.system("ln -s /etc/passwd <src>/link.txt")
fs.copyTree("<src>", "<dst>")     # 修复前：<dst>/link.txt 是一份 /etc/passwd 内容拷贝
fs.copyTree("<src>", "<src>/inside")   # 修复前：不拒绝，复制自身
# followLinks 语义不存在；环形链接（a/self -> a）依赖 std 实现的未指定行为
```

## 影响

- fs.read 边界弱化：门控只看 copyTree 的 src/dst 两个根，树内链接指向的第三个位置被静默读取。
- 复制放大/失控：环形链接在跟随语义下无防护；拷贝结果的形状依赖标准库实现细节。
- `dst` 在 `src` 内的调用复制自身，可能产生嵌套复制或异常行为。

## 根因方向

树复制委托给 `std::filesystem::copy(recursive)`，其默认跟随条目符号链接（`copy_symlinks` 未指定），且无环路检测；复制工具的业界默认（系统级工具与现代运行时）是"链接按链接复制"，`follow` 是显式选项。

## 修复方向（已落地）

自控递归 walker：
- 默认（`followLinks=false`）`copy_symlink` 重建链接文本（悬空链接也复制），不读目标 → 无外读、无环路；
- `followLinks=true`：目录链接展开（canonical 集合查重，命中抛 ELOOP）、文件链接 `copy_file` 目标内容、悬空链接抛 ENOENT；
- `dst` 的 canonical 路径落在 `src` 的 canonical 前缀内（或相等）→ 抛 EINVAL；
- 目录 `create_directory(to, from)` 保留源权限位，文件 `copy_file` 同样带权限；
- 其它条目类型（fifo/socket/设备）跳过；
- 注册签名升级为 `(src, dst, followLinks=false)`，支持关键字调用。

## 复现

```bash
# 修复前：第 1 段 isLink 断言失败（链接被展开为内容）、第 3 段不抛错、第 4 段不拒绝
# 修复后：全段通过，且 followLinks=true 的展开/环路/悬空行为各自成立
output/bin/al tests/fs/test_fs_copy_tree_links.al
```
