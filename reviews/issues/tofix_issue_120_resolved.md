# tofix_issue_120: SPEC delay fixture 迁移 ALang（dogfooding）

- **根因**: `tests/SPEC/support/delay_server.py` 为 Python mock server，
  违反 AGENTS.md「Test / Helper Scripts Must Be ALang」铁律；ALang
  `http.server` 能力已覆盖其全部功能。附带固定端口 19199 无就绪探测。
- **修复**: ① 新增 `tests/SPEC/support/delay_server.al`——`http.server` +
  `req["path"]` 解析 + `time.sleep` 延迟；Python `str(float)` 渲染形态经
  `PyFloatStr` 保真（整数秒补 ".0"，ALang `str(3.0)` 渲染为 "3"）；可选
  `lifetimeSec` 参数供手动运行自终止（套件运行器省略该参数并自行管理
  进程）。② `tests/SPEC/run.sh` 启动命令换为 `$AL_TEST_BIN delay_server.al
  $DELAY_PORT`，并增加 listener 就绪探测（最长 5s，未就绪输出 WARNING
  归因行）。③ `test_http_timeout.al` 头注释同步。④ 删除
  `delay_server.py`。
- **实施备注**: 首版迁移曾因 #123（hv 服务端单线程逐请求阻塞）受阻回退；
  #123 修复后重启迁移，重叠延迟请求真并发。
- **验证**: `test_http_timeout.al` 四段断言全过（含原 step 4 的重叠窗口
  形态）；`/delay/1` 与 `/delay/2` 并发飞行实测各自按自身延迟返回；
  契约逐项保真（`ok-sleep-3.0` 渲染、非 delay 路径 `ok-sleep-0.0`、
  多段路径取首段、非法数字按 0）。
- **状态**: tofix（待审计方验收）
- **审计方验收（2026-10-02）**: resolved。delay_server.al 提交入库（PyFloatStr 保真 +
  lifetimeSec 自终止），并入 SPEC 套件；全量双轮 SPEC 段全绿（含 12.3.3 延迟
  语义端到端）；dogfooding 铁律恢复。
