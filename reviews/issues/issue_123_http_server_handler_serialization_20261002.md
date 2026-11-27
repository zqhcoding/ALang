# Issue #123: [http.server/中] 单实例内重叠的慢 handler 被串行化：前一个 handler 完成之前，后续请求得不到处理

- **分类**: 运行时/原生模块（http.server 每请求 handler 协程的派发与挂起恢复交互）
- **风险**: **中**（慢 handler（长轮询、代理、限速响应）会把同一实例的全部后续请求
  拖成串行处理；在常规的服务端并发假设下，客户端超时语义失效）
- **日期**: 2026-10-02
- **状态**: resolved（2026-10-02 审计方验收通过：守卫 `test_http_server_concurrent_delay.al` 实测转绿，异步完成的所有权转移与写入形态已与既有 SSE 流对齐，审读通过；`tofix_issue_123_resolved.md`）
- **历史**: tofix（开发方修复已合入：非流式请求改为异步完成（HTTP_STATUS_NEXT + 完成路径写响应），
  移除 hv 单工作线程上的逐请求阻塞等待；守卫转绿 + http 类别 40/40 ×3 全绿，待审计方验收）

## 复现测试用例

- `tests/http/test_http_server_concurrent_delay.al` + `.expected`
  （当前 RED（失败）：3s+3s 重叠发起，错峰 1s。
  第二个请求实测 5.01–5.04s 才完成，期望各自按自身的 3s 完成）
- 发现路径：issue_120（把 SPEC 的 delay fixture 从 Python 迁移到 ALang）。Python
  版逐线程 sleep 天然并发，ALang 版实测被串行化，迁移因此中止。

## 最小复现

```al
function Handler(req) {
    if req["path"] == "/now" { return "now" }
    time.sleep(3)
    return "slept"
}
s = http.server("127.0.0.1", P, Handler)
co { s.serve() }
a = co Get("/delay")     # t=0 启动，服务端 sleep 3s
time.sleep(1)
b = co Get("/delay")     # t=1 启动
r2 = b.result            # 实测 t≈6s 才返回（b 自身耗时 5.03s，预期 ~3s）
```

实测矩阵（2026-10-02，默认并行 M:N 运行时）：

| 形态 | 结果 |
|---|---|
| 同实例，两个重叠 sleep handler | 第二个 5.03–5.04s（= 第一个剩余 2s + 自身 3s，一个接一个串行执行） |
| 同实例，park 期间派发即时 handler（/now） | 0.4ms 返回；派发本身未被阻塞 |
| 同实例，handler 改自旋 + `yield`（无 park） | 第二个仍 5.05s；处于可运行状态的协程并不会让派发提前发生 |
| 同实例，handler 发起流式响应后 park 写协程 | 同样 5.03s，且跨协程 streamWrite/streamEnd 上下文丢失（body 为空） |
| 两个独立实例（同 handler、双端口） | 第二个 3.03s ✓ 并发完全正常 |
| 客户端并发无关性 | 客户端协程化请求已排除（a/b 均为 co） |

## 根因方向（定案，2026-10-02 修复实施）

真正的根因在 hv 服务端单工作线程上的逐请求同步阻塞（与 M:N 调度器无关。
早前"READY 协程积压"的读数是 handler 侧时钟与派发日志错位造成的误导）：

1. `http_hv.cc` ctxHandlerFactory：非流式请求在 hv 线程上
   `while (running && !responseReady) cv.wait_for(100ms)` 阻塞等待 ALang
   handler 完成（等待结束后才按 isStream 分支返回）；
2. `qs->server->setThreadNum(1)`：hv 仅一个 loop 工作线程。

两者叠加的结果：请求 a 的 ctx handler 占住唯一的 hv 线程直到 a 完成（3s）。期间
b 的 TCP 连接在内核 backlog 中不被 accept。`[HttpHv] request queued`
时间线（a=11.695 / b=14.702，正好相差 a 的 handler 时长）与 handler 自报进入
时刻完全吻合。vm:debug 中派发 post 的"迟到"是该阻塞的下游结果。

**修复**：ctx handler 对两种形态一律 `return HTTP_STATUS_NEXT`（writer 已
存入 req），响应改由完成路径写出：普通请求在 `HttpHvRespondRequest` 内
`writer->response` + `End()` 并接管 req 所有权（delete）；SSE 路径不变
（`HttpHvStreamEnd` 原有语义）。hv 单线程回归纯 IO 角色，accept/queue/
wakeup 不再被慢 handler 阻塞。嵌入式无协程模式（heapFrame==nullptr 的
同步 dequeue 循环）语义保持不变（响应改从服务线程写出）。

验证：conc_probe 矩阵（b 的 handler 进入 3.00s → 1.003s）+ #123 守卫
转绿 + http 类别 40/40 ×3（流式/SSE/TLS 全过）。

## SPEC 引用

- §12.3.2（http.server）：SPEC 未言明单实例并发处理语义，属于 spec-ambiguous
  （规范未明确）。按所有者定案：文档化为「单实例顺序处理」限制，或修复为并发派发。
  客户端超时契约（§12.3.3）以服务端并发为隐含前提（Python fixture 的行为
  就是并发）。
- §13.3/§24.3.1（调度/抢占）：自旋协程饿死事件循环泵这一问题，与规范中无信号抢占的
  既定差异存在关联。

## 危害评估

- 服务端工作负载（长轮询、慢上游代理、限速响应）在单实例上被单个慢
  handler 完全串行化，吞吐下降到 1/并发数；
- 客户端超时语义失真：服务端排队时间计入响应时间，TimeoutError 归因困难；
- 测试基建：Python 逐线程 fixture 的既有语义（issue_120 的 §12.3.3 超时
  测试依赖）在 ALang 服务端无法复刻。

## 复现命令

```
timeout 120 bash tests/run.sh --test tests/http/test_http_server_concurrent_delay.al
# 预期（修复前）：FAIL，second-elapsed≈5.0s；修复后：CONCURRENT-DELAY-OK
```
