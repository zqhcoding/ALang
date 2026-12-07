# tofix_issue_332: removeTree / copyTree / rename 的符号链接根语义

- **状态**: resolved（2026-12-07 审计方验收：三张 SPEC fs 符号链接守卫直跑 PASS）
- **根因**: `FsRemoveTree` 和 `FsCopyTree` 先把路径交给 `ResolvePath`
  （`weakly_canonical`，会跟随符号链接），再对解析后的路径执行树操作。路径根部是
  符号链接时，删除/复制落到链接目标上，链接本身留在原地，调用成功返回且没有告警。
  `FsRename` 也有同样的解引用形态，与 `rename(2)` 的目录项语义不符。
- **修复**（`modules/fs/fs_adapter.cc`）:
  1. 新增 `RefuseSymlinkRoot`（第 181 行）。`removeTree`（第 2633 行）与
     `copyTree` 的 src/dst（第 2661 行）在解析路径之前先用 `PlatformIsSymlink`
     检查根部；命中即抛 `OSError`，消息带 `weakly_canonical` 解析出的目标路径，
     并提示改用 `removeFile` 处理链接本身。
  2. 新增 `CanonicalParentKeepLeaf`（第 201 行）。`FsRename`（第 1763 行）只规范化
     父目录、保留叶子原文，链接作为目录项被移动或替换，不再解引用。父目录的 `~`、
     相对段和中间层链接照常解析。
  3. `SPEC_zh.md` 的 `fs.removeFile`/`removeTree`、`rename`、`copyTree` 与
     `fs.open` 边界小节同步；`SPEC_en.md` 本次补齐对应英文段落。
- **守卫**:
  - `tests/SPEC/16_stdlib_modules/7_fs/test_fs_removetree_symlink.al`（原 RED，转绿）
  - `tests/SPEC/16_stdlib_modules/7_fs/test_fs_symlink_roots.al`
  - `tests/SPEC/16_stdlib_modules/7_fs/test_fs_symlink_write_semantics.al`
  - `tests/SPEC/16_stdlib_modules/7_fs/test_fs_symlink_probe.al`
- **验证**:
  - 五个守卫直跑 rc=0：`test_fs_removetree_symlink.al`、`test_fs_symlink_roots.al`、
    `test_fs_symlink_write_semantics.al`、`test_fs_symlink_probe.al`，以及
    `tests/SPEC/20_governance/3_capability_gates/test_capability_fs_open_write.al`。
  - `bash tests/run.sh --fresh --only fs,cli`：三轮各 40 项，fs 类目 34/34 全过；
    唯一失败是 cli 下三张仍为 RED 的守卫（`test_al_options_budget_flags.al`、
    `test_allow_flag_value_optional.al`、`test_permission_no_eval_composition.al`），
    与本单无关。
  - 下游 FreeAccess 全量回归在修复提交前已全绿（见提交说明）。
- **验收门槛**: `tests/SPEC/16_stdlib_modules/7_fs` 与 `tests/fs` 聚焦全绿，
  符号链接根不再被解引用。Windows 侧依靠 `PlatformIsSymlink`（`GetFileAttributesW`
  的 `FILE_ATTRIBUTE_REPARSE_POINT`），提交说明记录的下游实机结果覆盖该臂。
