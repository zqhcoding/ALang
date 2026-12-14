# Issue #120: [SPEC 测试基建/低] `delay_server.py` Python mock server 违反 dogfooding 铁律

- **分类**: 测试基建（SPEC §12.3.3 http 客户端超时测试的 fixture 服务）
- **风险**: 低（功能正确，但违反 AGENTS.md「Test / Helper Scripts Must Be ALang」
  的硬性约束；另外固定端口可能与本机其他程序冲突）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 审计方验收通过。#123 修复后迁移完成：delay_server.al
  写入支持目录（PyFloatStr 保真 + lifetimeSec 自终止），并入 SPEC 套件；
  `test_http_timeout.al` 四段断言全部通过，其中包括重叠窗口的真并发场景；
  SPEC 全量套件连续两轮全绿；见 `tofix_issue_120_resolved.md`）
- **历史**: open（迁移方案已有结论并完成首版实现。实施受阻于新立 #123：
  ALang 版 fixture 的重叠延迟请求在单实例 http.server 内被串行化，
  test_http_timeout 步 4 超时。Python fixture 暂留，待 #123 修复后重启迁移）

## 复现测试用例

- 消费方：`tests/SPEC/12_module/3_native/3_http/test_http_timeout.al`
  （§12.3.3 每请求超时语义，依赖 `127.0.0.1:19199` 上的延迟响应服务）。
- 启动点：`tests/SPEC/run.sh:60`（`python3 support/delay_server.py $DELAY_PORT`）。

## 违例描述

AGENTS.md「Test / Helper Scripts Must Be ALang (dogfooding)」：mock server
必须以 ALang 编写并用 `output/bin/al` 运行，仅当 ALang 真实能力缺失时才可
例外且需报告 gap。现状：

1. `tests/SPEC/support/delay_server.py`（54 行 Python：socket + threading +
   time.sleep 手写 HTTP/1.1 响应）——ALang 的 `http.server`（#90 起含 TLS
   服务端能力）完全覆盖该需求，无 gap 可主张；
2. Python 依赖使 SPEC 套件在无 python3 的环境静默降级（run.sh 有
   `[ -f ... ] && command -v python3` 双守卫，缺 python3 时 timeout 测试的
   fixture 起不来，测试语义失效）；
3. 固定端口 19199 无回退：与本机其他占用者碰撞时 fixture 起不来
   （run.sh 未校验 bind 结果，测试将以连接失败形式报错，归因困难）。

## 契约锁定（迁移保真要求）

自 `delay_server.py` 实测锁定，迁移版必须逐字保真：

- 路径 `/delay/<seconds>`：延迟 `<seconds>` 秒后响应 200，body
   `ok-sleep-<seconds>`，其中 `<seconds>` 为 Python `str(float)` 形态
  （整数秒渲染为 `3.0` 而非 `3`——ALang `str(3.0)` 渲染为 `3`，需在
  fixture 内补 `.0` 后缀逻辑，实测 `test_http_timeout.al` 断言
  `body == "ok-sleep-3.0"`）；
- 非 `/delay/` 路径：立即响应 200，body `ok-sleep-0.0`；
- 多路径段（`/delay/3/x`）取第一段为秒数；非法数字按 0 处理；
- 并发连接不串扰（ALang http.server 每连接独立处理，天然满足；
  现消费方为顺序请求，无并发硬需求）。

## 根因方向

历史 fixture 先于 dogfooding 规则成文（阶段 7A 时段）。迁移方案（开发方随本单合入）：

1. 新增 `tests/SPEC/support/delay_server.al`（`http.server` + `req["path"]`
   解析 + `time.sleep`，端口取 `sys.argv[1]`，缺省 19199）；
2. `tests/SPEC/run.sh` 启动命令换为 `"$AL_BIN" "$SCRIPT_DIR/support/delay_server.al" "$DELAY_PORT"`；
3. `test_http_timeout.al` 头注释路径同步；
4. 删除 `delay_server.py`；
5. 端口占用冲突：run.sh 增加 listener 就绪探测（探测失败立即 FAIL 并归因），
   端口机制本身维持现状（改随机端口属特性级，另行立单）。

## SPEC 引用

- 行为契约：A_LANG_SPECIFICATION.md §12.3.3（http 客户端超时）。
- 约束来源：AGENTS.md「Test / Helper Scripts Must Be ALang (dogfooding)」
  与「Exceptions: … report the gap explicitly」。

## 危害评估

- 双语言栈侵蚀 dogfooding 目标（语言自身能力本可覆盖）；
- 无 python3 环境下 SPEC §12.3.3 超时语义失去 fixture，测试假绿/假红；
- 固定端口碰撞时归因成本高。

## 处置记录

- 2026-10-02 开发方清理批次：delay_server.al 首版实现完成（http.server +
  req["path"] 解析 + 延迟响应；Python str(float) 形态经 PyFloatStr 保真；
   顺序延迟四路径实测逐字吻合契约）。并发形态受阻：test_http_timeout
  步 3/4 的服务端 handler 在客户端超时后仍持有派发槽，步 4 的 3s 延迟
  实测 5s+ 返回（默认超时 5s）→ 超时失败。定位为 http.server 单实例
  handler 串行化（park/自旋/流式三形态同症状，双实例对照并发正常），
  新立 **issue_123**。迁移回退（run.sh/注释/fixture 暂还原），Python
  fixture 暂留；#123 修复后按本单「根因方向」重启迁移。
- 顺带实测记录：`time.sleep` 在协程内为停车式实现（非阻塞，SPEC
  §12.3.8），handler 串行化根因不在 sleep 本身。
