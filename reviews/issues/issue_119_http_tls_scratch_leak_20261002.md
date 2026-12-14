# Issue #119: [测试基建/低] `test_server_tls.al` scratch 目录缺少退出路径上的清理，异常退出即产生泄漏（52 个实证）

- **分类**: 测试基建（tests/http 临时目录生命周期）
- **风险**: **低**（不涉解释器行为；泄漏物为自签名证书/密钥 + 空服务目录，gitignored，
  但长期堆积会污染工作区，并加大 `tests/` 卫生审计的负担）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 审计方验收通过：scratch 计数 0→0、存量 52 清零、断言语义没有任何改动；`tofix_issue_119_resolved.md`）

## 复现测试用例

- 泄漏源：`tests/http/test_http_server.al` 同族的 `tests/http/test_server_tls.al`
  （#90 服务端 TLS 守卫）。该测试本身 rc=0 全绿；问题出在它的 scratch 目录生命周期管理上。
- 实证（2026-10-02 工作区清点）：

```
$ ls -d tests/http/.tmp_srv_tls_* | wc -l
52
```

## 最小复现

`tests/http/test_server_tls.al:21`：

```al
scratch = path.join(path.dirName(sys.argv[0]), ".tmp_srv_tls_" + str(os.pid()))
if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
```

- 入口处仅清理同名 pid 的残留目录（只有 pid 被复用时才生效），测试体结束后没有任何退出路径上的清理；
- 断言失败、assert 中止、套件超时被杀、Ctrl-C 等任何异常退出路径都会把
  `srv.pem`/`srv.key` 与目录留在 `tests/http/` 下；
- 这 52 个存量目录是多轮历史运行异常退出累积的结果（包括断点续跑中断、跨轮并发运行留下的 pid 目录）。

## 根因方向

scratch 生命周期缺少出口路径。修复方向（开发方已有结论，随本单合入）：

1. 测试体自 scratch 创建起包入 `try { ... } finally { fs.removeTree(scratch) }`
   （SPEC §18.1.5 规则 6：SKIP 早退 `return` 路径 finally 照常执行）；
2. 入口的同名 pid 预清理保留（双保险）；
3. 断言逻辑零改动（该文件为 #90 守卫，本单授权范围仅限 scratch 生命周期）。

修订（2026-10-02，实施期发现编译器缺陷）：形态 1 的字面实施（保留
`if ... { SKIP; return }` 早退守卫 + try/finally 包裹测试体）触发了新立
issue_122：顶层守卫的假分支 JumpFalse 回填写错了位置，落到了守卫体的 return 上，
模块静默退出，测试结果却显示通过（假绿）。定论改用等价形态，即把守卫条件取反：
`if !hasOpenssl { SKIP } else { try { ...体... } finally { removeTree } }`。
早退 return 消除后编译正确（实测全部通过），清理契约不变；
SKIP 早退路径本就没有创建 scratch，无需清理。

## SPEC 引用

- 不涉 SPEC 行为条款。依据 AGENTS.md「套件与工作区卫生」纪律与测试基建
  自清理惯例（对照 `tests/SPEC/run.sh` 注册的 cleanup() 陷阱函数：fixture 服务进程
  退出即回收其资源，测试产生的临时文件不留痕迹）。

## 危害评估

- 泄漏物包含有效期 2 天的自签名私钥（srv.key）。它虽仅绑定 localhost 测试端口，
  但长期堆积仍会造成密钥材料在磁盘上扩散；
- 目录名含 pid，52 个目录跨越多台机器/多轮执行，无法从目录名反推各自属于哪一轮；
- 干扰 `tests/http` 目录的人工巡检与基于目录清单的排查。本工单就是在盘点过程中发现的。

## 处置记录

- 2026-10-02 开发方清理批次：删除全部 52 个存量目录（gitignored，无需入库记录）；
  `test_server_tls.al` 按「根因方向（修订）」改造：if/else 取反守卫条件 +
  try/finally 覆盖所有退出路径的清理（断言逐字保留）。实测成功路径与 finally 路径
  都没有留下残留，连续复跑也没有产生新的泄漏；本单状态 open → tofix，待审计方验收后 resolved。
  实施期连带发现编译器静默假绿缺陷，新立 issue_122。
