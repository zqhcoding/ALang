# Issue #346: [fs·高] 链接根守卫按原始拼写探测：~/link、link/、link/. 绕过守卫作用到链接目标

- **分类**: fs 模块（破坏性操作符号链接安全）
- **风险**: 高（removeTree/removeDir/removeFile/copyTree 对链接的守卫可被拼写变体绕过，作用到链接目标：删错树/删错文件，与历史 fs 删除事故同族）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。修复：新增共享 `ExpandTildePrefix`（ResolvePath 与探测同模型）与 `RootProbePath` 词法规范化（tilde 展开 + 尾部分隔符/`.`/`..` 尾段消除，`link/x/..` 归约为 `link`）；`RefuseSymlinkRoot`/`FsRemove`/`FsRmdir` 三处探测统一走规范化拼写，removeFile 命中链接时 unlink 落在规范化路径。A/B 复现：旧二进制 `removeTree("<link>/")` 实删目标树，新二进制全矩阵拒绝。守卫：新增 `test_fs_symlink_root_spellings.al` 全矩阵（4 拼写 × 4 操作 + removeFile 删链接契约），`test_fs_remove_dir_symlink.al` 补 tilde/尾分隔符臂；symlink 相关四守卫同跑全绿）

## 现象

守卫先对**原始拼写**做 `lstat` 判链接（`PlatformIsSymlink`），未命中再走 `ResolvePath`（展开 `~` 后 `weakly_canonical`，跟随叶链接）。因此：

- `fs.removeTree("<base>/link/")`：尾随分隔符使 lstat 解析叶，答非链接；ResolvePath 跟到目标树，`remove_all` 删除目标整树，链接残留为悬空；
- `fs.removeTree("~/work/cache")`：lstat 看到字面 `~`（ENOENT），ResolvePath 展开后再跟链接；
- `link/.`、`link/<name>/..` 同型；
- `fs.removeDir("link/")` 删除目标的空目录；`fs.copyTree(src, "link/")` 并入空目标、`fs.copyTree("link/", dst)` 复制目标；
- `fs.removeFile("~/dotfiles/bashrc")`（链接）：lstat ENOENT 跳过链接分支，解析后删除目标文件（SPEC 承诺删链接本身）。

四处调用点：`FsRemove`、`FsRemoveTree`/`RefuseSymlinkRoot`、`FsRmdir`、`FsCopyTree` 的根拼写探测。

## 影响

删除/复制作用于用户没有点名的目标。现有守卫只钉了普通拼写（`test_fs_symlink_roots.al` 等）与门控层 tilde（`test_capability_fs_tilde.al`），模块层拼写变体无覆盖。

## 根因方向

守卫探测与执行解析是两层：探测层不做 tilde 展开与尾分隔符归一，执行层做。凡"展开/解析发生在探测之后"的组合都可构造拼写绕过。

## 修复方向

统一为单一规范化入口：探测前先展开 `~`、剥离尾部分隔符与 `.`/`..` 尾段（保留叶名为 raw 的语义用 parent-resolved + raw-leaf，如 rename 的 `CanonicalParentKeepLeaf`）；或探测改在"解析出的叶分量"上用 lstat。守卫矩阵：`~/link`、`link/`、`link/.`、`link/x/..` × removeFile/removeTree/removeDir/copyTree，断言拒绝 + 目标零变化 + 链接仍在。
