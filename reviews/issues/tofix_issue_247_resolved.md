# tofix_issue_247 — fs.exists("") 返回 true（空路径被静默解析为 cwd）

- **状态**: tofix（2026-11-02 修复已合入，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_247_fs_exists_empty_path_20261102.md`；守卫 `tests/fs/test_fs_empty_path.al`

## 定案

`ResolvePath` 对空串执行 `weakly_canonical("")`，解析结果为当前目录。由此连锁失效：
`exists("")` 与 `isDir("")` 返回 true，`open("", "r")` 把 cwd 当文件打开，
`stat("")` 成功 stat 了 cwd。空串守卫判断全部失效（SPEC §12.3.6：
`fs.exists("")` 返回 false）。

## 修复

`modules/fs/fs_adapter.cc` `ResolvePath` 单点空串守卫：空入参原样返回空串，
不进入 `~` 展开与 canonical 化。平台调用对空路径自然失败：

- `exists("")`、`isDir("")`、`isFile("")` 返回 false（stat("") 始终返回 ENOENT）；
- `open("", "r")` 报 FileNotFoundError "open: file not found"；
- `stat("")` 报引导性错误；
- 非空相对路径（"." 等）行为不变。

选择单点修复而不是逐入口打补丁：所有路径消费方（open、stat、predicates、listdir）
获得一致语义（对齐 Python `os.listdir("")` 抛 FileNotFoundError 的先例），
后续新增入口不会遗漏。

## 验证

- 守卫：三谓词 false，open 与 stat 拒绝，`.` 与 `isDir(".")` 不回归；
- `bash tests/run.sh --only fs --fresh` 双轮全绿（14 用例）。
