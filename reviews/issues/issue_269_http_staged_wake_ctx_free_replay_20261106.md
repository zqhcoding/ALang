# Issue #269 — [native-module/http/中] 流式请求陈旧 staged 唤醒可跨 ctx 释放存活，地址复用时重放悬垂 resumeContext（下游 app 双崩）

- **分类**: 运行时（VM 协程唤醒 × native 模块 ctx 生命周期）——缺陷
- **风险**: **中**：需要「RUNNING 窗口内到达唤醒 + ctx 释放 + 后续 wait 的上下文复用同一地址」三重窗口交汇，单机一天 2 次的下游形态；语言层常规路径不触发
- **日期**: 2026-11-06
- **状态**: **resolved（2026-11-06 修复落树：新增 CancelStagedNativeWake 模块 API，http 模块在 ctx 释放前注销 staged 唤醒）**

## 观测行为（下游取证，崩溃转储摘录）

自由-loop 下游 app（LLM agent，SSE 流式 `http.post` + chunkCb）一天内两次
SIGSEGV，均发生在 M:N worker 的流式 resume 路径：

- `ThrowHttpCtxError+0x4c`（读 ctx 字段，fault addr 0x30）：resume 进入
  `ctx->errcode != 0` 分支后读取悬垂 ctx——ctx 已释放且首字节被复用改写；
- `ApiMakeString+0x28` ← `HttpMakeResponseObject+0x7c`（fault addr 0x50b040）：
  resume 读到 `ctx->resultStr` 为悬垂/复用指针后 strlen 触雷。

两处的 `api->resumeContext` 都由 VM 从 `hf->coroNativeContext` 交付——即一次
**被 VM 接受的 `CoroUnblock(hf, 已释放ctx)`**。

## 根因

VM 对「coroutine RUNNING 中到达的唤醒」做 early-wake staging
（`RecordEarlyWake(hf, ioContext)`，park.cc CoroUnblock 的 RUNNING 分支），
staged entry 携带**裸模块上下文指针**，在下一次 park 的 pending 匹配时重放。
流式 http 的窗口：

1. chunk 唤醒在 coroutine 正在 drain 前序 chunk（RUNNING）时到达 → staged；
2. 同一 resume 的 done/abort 路径随后 `HttpContextFree(ctx)`——staged entry
   **跨过释放存活**（仅 DONE 路径的 SweepEarlyWakes 会清理）；
3. 下一个请求的 `HttpContextNew`（同尺寸 calloc）大概率复用同一地址；coroutine
   在新 ctx 上 park 时，staged 重放的 `pendingCtx == stagedCtx`（同地址值相等）
   匹配成功 → `resumeContext = 已释放指针` → HttpPost 读复用后垃圾 → 崩溃。

同模块同尺寸复用多数恰好落在**新 ctx 恰好活着**的地址（良性空转 resume），
跨模块尺寸混淆（socket/fs 上下文落到该地址）时才是硬崩溃——与下游双崩形态
吻合，也是复现罕见的原因。stream 唤醒链的 `s->active` 守卫只覆盖 posted
回调路径，覆盖不了 RUNNING-staging。

## 修复（2026-11-06 落树）

- VM 新增模块撤销原语 `CancelStagedNativeWake(hf, ioContext)`
  （scheduler.cc，镜像 SweepEarlyWakes 的清理与 abandoned-park 释放）；
  `LangModuleApi` 尾部追加函数指针（保持模块 ABI 稳定，SetAttrBorrow 同款）；
- http 模块 `HttpContextFree` 在释放前注销 `(ctx->langCoro, ctx)` 的全部
  staged entry 并清空 `langCoro`——staged 唤醒不再跨过 ctx 生命周期，
  地址复用重放失去输入。

## 复现/守卫

`tests/http/test_http_post_streaming_stale_wake_reuse.al`：burst 流式响应
（chunkCb 自旋占片，迫使 chunk 唤醒在 RUNNING 窗口到达 → staging），结束
释放后立即发起下一请求循环 40 轮，逐轮断言响应体只含本轮 token、chunk 无
跨轮污染。局限（如实记录）：同模块同尺寸地址复用落在活 ctx 上时错投为良性
空转，探针无法确定性触发硬崩溃——A/B（回退模块侧注销）探针双绿；修复的
正确性由构造不变量保证（staged entry 不再跨过 free 存在），探针作为流式
精确性回归守卫。

## 验证

- 探针 3/3 rc=0（40 轮精确断言）；`tests/run.sh --only http` 46/46 × 4 轮。

## 复现命令

```
# 下游形态：SSE 流式 http.post + chunkCb 长跑（释放后跨请求 ctx 地址复用）
# 树内守卫：al tests/http/test_http_post_streaming_stale_wake_reuse.al
```
