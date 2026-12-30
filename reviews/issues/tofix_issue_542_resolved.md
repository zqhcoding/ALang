# tofix_issue_542 — copyTree 目标侧子目录创建失败仍归因源路径（#345 残留）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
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

## 平台注记（2026-12-19 批 1 bundle 验证轮）

Windows x64（MSVC）实机：守卫在 `fs.chmod(dst, 493)` 处抛 `OSError: chmod is not
supported on Windows`——守卫自身的 chmod 前提在 Windows 不成立（#215 家族：
Windows 面夹具前提），非本修复缺陷；macOS 守卫 PASS 为本票验收判据，Windows
臂待守卫按平台收窄后补跑。

## Windows 臂收窄（2026-12-22）

守卫的 Windows 分支改为文件占位目标根：Windows 不支持 chmod，目的根被文件
占用时触发同一处目标侧子目录创建失败，归属断言相同（`e.path` 指向目标）。
macOS/Linux 保持只读目的目录形态。守卫更新后 macOS 直跑 PASS；Windows 臂在
下一轮 bundle 验证中补跑确认。
## 审计方验收记录（2026-12-30）

审计方守卫 `tests/fs/test_fs_copytree_error_attribution.al` 直跑通过；Windows 分支的守卫收窄与发现单一致。
