# Issue #542: [fs·低] copyTree 目标侧子目录创建失败仍归因源路径

- 类别：fs 错误归属
- 风险：低（运维排错指向错误目录）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_542.md）

## 现象（实测，macOS arm64 release）

目的目录设为只读（chmod 365）后 `fs.copyTree(src, dst)`：

- 抛 OSError/EACCES（正确）；
- `e.path == <src>`（源路径）——拷文件与 follow 链接建目录两路已附目标路径，普通子目录建目录仍归因源路径。

## 复现测试用例

`tests/fs/test_fs_copytree_error_attribution.al`（守卫已写入仓库，当前 RED：`target-side failure attributed the wrong path`）。

## SPEC 引用

§16（fs 错误属性：`.path` 指向操作失败的目标路径）。

## 源码证据

`modules/fs/fs_adapter.cc:3160`（ThrowCopyTreeError(... *st.origSrc ...)）。

## 修复方向

该站点改附目标路径，与同函数其余两站点一致。
