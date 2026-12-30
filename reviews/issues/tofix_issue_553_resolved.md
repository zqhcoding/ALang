# tofix_issue_553 — chunkCb 抛错的报错按时序丢失的修复（#553）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_553_windows_chunkcb_nested_block_silent_20261223.md`

## 根因（插桩取证定论）

流式 resume 排空循环（`http_adapter.cc`）对 `api->Call(chunkCb)` 违反嵌套调用的 pending
契约：嵌套调用边界把回调抛出的异常暂存为本模块 apiState 的 pending 报告并返回 void 槽
（"模块在 Call 后检查 PendingError"），但 drain 既不检查也不消费——报错只能靠时序运气
浮出：最后一次报错之后如果恰好没有再入（下一个 chunk 的 Call 入口、下一次 resume 的
CallNative 入口都会 `ClearPendingError`），报错才活到 `http.post` 的原生调用边界被上抛；
Windows 的投递时序在最后一个报错回调之后必然还有一次再入，报错被清，`http.post` 正常
返回 Response——"nested block 被静默放行"。

插桩定论链：`[SLEEP-DIAG]`（同步回退）全程零命中，证伪"投递线程无帧"假说；`[PARK-DIAG]`
Windows 轮 123 条全部为 `refuse:`（嵌套拒绝正常触发）、零条 resume 分支吸收，证伪
"resumeContext 泄漏"假说；`test_http_post_chunkcb_return_corruption.al` 的
"catch-body rethrow escapes" 场景暴露同一丢失链（catch 内重抛的裸值同样丢失）。

## 修复内容

drain 循环在每次 `api->Call(chunkCb)` 之后检查结果槽：SPEC 钉定回调形态 `n(chunk) -> bool`
（返回 false 中止流），void 结果即"回调未返回决策"——回调已抛错（ApiCall 捕获并暂存）。
此时按 bool-false 同型收尾（abort/active 置位、chunkCb 释放、流状态清理）并直接返回，
**pending 报告原样保留**——`http.post` 的原生调用边界（`RaisePendingNativeError`）把它
逐字上抛，裸抛值的 payload 身份得以保持（模块侧经 PendingError 消费会清空报告，经
RaiseErrEx 重抛会把裸值包装成 RuntimeError——两条都破坏既有契约，故不用）。

## 守卫

- `tests/http/test_http_post_chunkcb_nested_block.al`（报告方守卫）：三轮全绿。
- `tests/http/test_http_post_chunkcb_return_corruption.al` 的 "catch-body rethrow
  escapes to the caller" 场景：修复前该场景同样丢失裸值（`"second:first"` 无法原样逃逸），
  修复后 `c9Threw == "second:first"` 精确成立。
- `tests/http/test_http_chunkcb_wg_wait_refusal.al`、`tests/exception/
  test_callback_internal_catch.al`（回调内部捕获后正常返回的既有形态）不受影响。

## 验证记录（2026-12-23，macOS arm64）

- 四个守卫直跑全过；http+exception 聚焦套件三种运行模式 87/87 × 3 + stress 61/61 全绿。
- Windows/Linux 侧以修复后验证轮为准（chunkcb 三轮 FAIL 形态预期消失），随下一轮补记。

## 审计方验收记录（2026-12-30）

守卫 `tests/http/test_http_post_chunkcb_nested_block.al`、`tests/http/test_http_post_chunkcb_return_corruption.al`、`tests/http/test_http_chunkcb_wg_wait_refusal.al`、`tests/exception/test_callback_internal_catch.al` 直跑通过。
