# tofix_issue_542 — copyTree 目标侧子目录创建失败仍归因源路径（#345 残留）

- **状态**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_542_copytree_error_attribution_20261219.md`

## 根因与修复

`fs_adapter.cc` CopyTreeWalk 的普通子目录 `create_directory` 失败仍按源路径归因
（`ThrowCopyTreeError(... *st.origSrc ...)`），而同函数的文件拷贝与符号链接
创建两路早已附目标路径。该站点改附目标路径（`CopyTreePathKey(to)`），与
`§16` 的 `.path` 指向操作失败目标路径的契约对齐。

## 守卫

`tests/fs/test_fs_copytree_error_attribution.al`（审计方守卫，未改动）：
目的目录只读后 `e.path` 断言目标路径。

## 验证记录（macOS arm64，release 构建，2026-12-19）

修复前守卫 RED（target-side failure attributed the wrong path）；修复后守卫
PASS；fs 类目聚焦套件零新增失败（此前一轮 fs 聚焦除本单守卫外已全绿）。
