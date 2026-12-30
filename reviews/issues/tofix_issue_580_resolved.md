# tofix_issue_580 — fs.exists 计入 Windows 的 AF_UNIX 端点文件（#580）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-28 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_580_fs_exists_af_unix_reparse_20261228.md`

## 根因回顾（更正原推断）

`fs.exists` = `ResolvePath` + `PlatformStat`，Windows 分支是 CRT `_wstat`。`_wstat`
要先打开路径，AF_UNIX 端点（AF_UNIX 专属 tag 的 `IO_REPARSE_POINT` 文件）的打开被拒，
stat 失败即“不存在”。原工单推断的“GetFileAttributes 形态查询不可见”不成立：属性查询
不打开文件、对重解析点可见（方向相反），且它本来就不在 exists 的调用路径上。

## 修复内容

- `FsExists` Windows 分支：`_wstat` 失败时回退 `GetFileAttributesW`，命中即存在。
  `isFile`/`isDir` 保持不变（对端点为假，与 POSIX 一致）。

## 守卫

`tests/fs/test_fs_exists_unix_endpoint.al`：`al verify --control=unix:` 承载端点，连接
就绪后断言 exists 为真、isFile/isDir 为假。

## 验证

- macOS：守卫通过（POSIX 本就为真）。
- Windows：待实机复验（端点实测由 #580 立案探针取得：连接成功而 exists 为假；修复后
  exists 应为真）。

## 审计方验收记录（2026-12-30）

守卫 `tests/fs/test_fs_exists_unix_endpoint.al` 在 Windows 构建主机与 macOS 上直跑通过。
