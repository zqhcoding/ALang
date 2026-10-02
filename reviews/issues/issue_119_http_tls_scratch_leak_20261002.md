# Issue #119 — [测试基建/低] `test_server_tls.al` scratch 目录无出口清理，异常退出即泄漏（52 个实证）

- **分类**: 测试基建（tests/http 临时目录生命周期）
- **风险**: **低**（不涉解释器行为；泄漏物为自签名证书/密钥 + 空服务目录，gitignored，
  但长期堆积污染工作区并放大 `tests/` 卫生审计成本）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 蓝军验收通过：scratch 计数 0→0、存量 52 清零、断言语义零改动；`tofix_issue_119_resolved.md`）

## 复现测试用例

- 泄漏源：`tests/http/test_http_server.al` 同族的 `tests/http/test_server_tls.al`
  （#90 服务端 TLS 守卫）。该测试本身 rc=0 全绿；问题在其 scratch 目录生命周期。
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

- 入口处仅清理**同名 pid** 的残留（pid 复用时才生效），测试体结束后**无任何出口清理**；
- 断言失败、assert 中止、套件超时被杀、Ctrl-C 等任何异常退出路径都会把
  `srv.pem`/`srv.key` 与目录留在 `tests/http/` 下；
- 52 个存量即多轮历史运行异常退出（含断点续跑中断、跨轮并发 pid 遗留）的累积。

## 根因方向

scratch 生命周期缺少出口路径。修复方向（红方已定案，随本单合入）：

1. 测试体自 scratch 创建起包入 `try { ... } finally { fs.removeTree(scratch) }`
   （SPEC §18.1.5 规则 6：SKIP 早退 `return` 路径 finally 照常执行）；
2. 入口的同名 pid 预清理保留（双保险）；
3. 断言逻辑零改动（该文件为 #90 守卫，本单授权范围仅限 scratch 生命周期）。

**修订（2026-10-02，实施期发现编译器缺陷）**：形态 1 的字面实施（保留
`if ... { SKIP; return }` 早退守卫 + try/finally 包体）触发新立
**issue_122**（顶层守卫假分支 JumpFalse 回填错落至守卫体 return → 模块
静默退出假绿）。定案改用等价形态：守卫反形为
`if !hasOpenssl { SKIP } else { try { ...体... } finally { removeTree } }`——
早退 return 消除后编译正确（实测全过），清理契约不变；SKIP 早退路径本就
未创建 scratch，无需清理。

## SPEC 引用

- 不涉 SPEC 行为条款。依据 AGENTS.md「套件与工作区卫生」纪律与测试基建
  自清理惯例（对照 `tests/SPEC/run.sh` 的 cleanup() 陷阱：fixture 服务进程
  退出即回收，测试临时物不留痕）。

## 危害评估

- 泄漏物含有效期 2 天的自签名私钥（srv.key）——虽仅绑定 localhost 测试端口，
  长期堆积仍是密钥材料散布；
- 目录名含 pid，52 个目录跨越多台/多轮执行，无法从目录名反推归属轮次；
- 干扰 `tests/http` 目录的人工巡检与基于目录清单的排查（本单即盘点中发现）。

## 处置记录

- 2026-10-02 红方清理批次：删除全部 52 个存量目录（gitignored，无需入库记录）；
  `test_server_tls.al` 按「根因方向（修订）」改造——if/else 反形守卫 +
  try/finally 全路径清理（断言逐字保留），成功路径与 finally 路径实测
  均零残留，连续复跑零新泄漏；本单状态 open → tofix，待蓝军验收后 resolved。
  实施期连带发现并新立 issue_122（编译器静默假绿）。
