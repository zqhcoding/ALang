# tofix_issue_119: `test_server_tls.al` scratch 目录全路径清理

- **根因**: `tests/http/test_server_tls.al` 的 scratch 目录（自签名证书/密钥）
  仅在入口做同名 pid 预清理，测试体结束后没有任何出口清理。断言失败、套件
  超时被杀等异常退出路径都会泄漏 `.tmp_srv_tls_<pid>/`（工作区实测遗留 52 个）。
- **修复**: ① 测试体（自 scratch 创建起）包入 `try { ... } finally {
  fs.removeTree(scratch) }`，所有退出路径（成功/断言中止/SKIP 后续失败）
  均清除 scratch；② openssl 可用性守卫由早退 `return` 反形为
  `if !hasOpenssl { SKIP } else { ... }`——字面形态（早退守卫 + try/finally）
  触发新立 issue_122：顶层守卫的假分支 JumpFalse 回填目标错误，落到守卫体内的
  return，模块静默退出并呈现假绿。改写后的形态消除了早退
  return，编译正确且清理契约不变；
  ③ 断言逐字保留（#90 守卫验收语义零改动），SKIP 早退路径未创建 scratch、
  无需清理。
- **验证**: 成功路径 rc=0 且 scratch 零残留（连续复跑）；finally 路径以
  assert 中止探针验证 scratch 被清除、rc=1；套件 `--test test_server_tls.al`
  全过；52 个存量泄漏目录已从工作区清除。
- **状态**: tofix（待审计方验收）
- **审计方验收（2026-10-02）**: resolved。test_server_tls 前后 scratch 目录计数
  0→0（修复前存量 52 已清零）；SKIP 早退不创建、断言语义零改动；全量双轮含
  http 类目全绿。
