# Issue #332: [stdlib/fs·高] removeTree 对根部符号链接做 realpath 解引用后整树删除链接目标

- 分类: 标准库 fs 模块（FsRemoveTree 路径解析 × 符号链接语义）
- 风险: 高（真实数据损毁事故已发生两次：下游仓库测试夹具清理 /tmp 下与真实 checkout 同名的路径时，经指向真实 checkout 的符号链接把整个 checkout 删除）
- 日期: 2026-11-27
- 状态: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_332_resolved.md`）。原状态记录：tofix（2026-11-27，待审计方验收。`FsRemoveTree`/`FsCopyTree`（src+dst）对根部符号链接拒绝并抛 `OSError`（消息含 `realpath` 目标）；`FsRename` 改为目录项语义——父目录规范化、叶子保留原始，链接本身被移动/替换而不解引用（rename(2)/Python/Go/Rust/Java 共识）。SPEC_zh 的 removeFile/removeTree/copyTree/rename 节补齐符号链接边界情形。失败态守卫 `test_fs_removetree_symlink.al` 转绿；新增 `test_fs_symlink_roots.al`/`test_fs_symlink_write_semantics.al`/`test_fs_symlink_probe.al` 全绿；下游 FreeAccess 回归全绿）

## 现象

`fs.removeTree` 对根部为符号链接的路径删除时，删除的是链接的目标树，链接本身保留为悬空
链接，且调用成功返回、无任何报错：

```bash
mkdir -p /tmp/spec_removetree_link_victim/deep && echo x > /tmp/spec_removetree_link_victim/deep/data.txt
ln -sfn /tmp/spec_removetree_link_victim /tmp/spec_removetree_link
output/bin/al tests/SPEC/16_stdlib_modules/7_fs/test_fs_removetree_symlink.al
# rc=1: victim tree deleted: removeTree dereferenced the symlink root
# /tmp/spec_removetree_link_victim 已不存在；/tmp/spec_removetree_link 链接保留
```

RED 守卫用例：`tests/SPEC/16_stdlib_modules/7_fs/test_fs_removetree_symlink.al`（当前
RED，修复落地后应转绿）。

## 根因方向

`modules/fs/fs_adapter.cc` 的 `FsRemoveTree` 先经 `ResolvePath`（实现为
weakly_canonical，跟随符号链接）得到 `resolvedPath`，再把 `resolvedPath` 交给
`std::filesystem::remove_all`。根部链接被解引用，删除落到目标树上。同文件 `FsIslink`
的注释已明确记录该解析语义（"ResolvePath uses weakly_canonical which follows
symlinks"）。对比之下 `FsRemoveFile` 按 POSIX unlink 语义只删链接本身（fs_adapter.cc
"Symlink is removed as the link itself" 分支），两个删除函数的符号链接行为不一致。

## 影响

- 任何与真实 checkout 同名的符号链接（手工建的跨仓快捷方式、下游测试夹具的固定路径）
  都会把 `removeTree` 变成对目标树的整树删除，且无告警。已造成两次下游 checkout 被整树
  删除的事故（2026-11-26 与 2026-11-27，均为下游仓库运行全量测试套件、夹具清理阶段触发）。
- 同类解引用模式需要一并审计：`FsCopyTree` 的目标路径同样先 ResolvePath 再 copy（向链接
  目标合并写入）；`FsRename`、`FsMkdir`（parents 链上有悬空链接时报
  "NotADirectoryError: mkDir: a path component is not a directory"）建议同批核对。

## 修复方向

`FsRemoveTree` 对根部符号链接拒绝并抛出带目标路径的明确错误（Python
`shutil.rmtree` 的先例：Cannot call rmtree on a symbolic link），或按 `removeFile`
语义仅摘除链接本身；倾向拒绝（显式失败优于静默改语义，调用方可显式改用 removeFile）。
修复后本 issue 的 RED 守卫用例应转绿；`FsCopyTree` 目标侧的同类防护随本批一并评估。
