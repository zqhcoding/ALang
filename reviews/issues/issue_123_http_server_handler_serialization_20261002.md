# Issue #123 — [http.server/中] 单实例内重叠慢 handler 串行化——前一个 handler 完成前后续请求得不到处理

- **分类**: 运行时/原生模块（http.server 每请求 handler 协程的派发与停车恢复交互）
- **风险**: **中**（慢 handler——长轮询/代理/限速响应——会把同实例全部后续流量
  串行化拖住；客户端超时语义在正常服务端并发假设下失效）
- **日期**: 2026-10-02
- **状态**: open（守卫已落盘，当前 RED；时序证据 + 分流对照齐备）

## 复现测试用例

- `tests/http/test_http_server_concurrent_delay.al` + `.expected`
  （**当前 RED**：3s+3s 重叠、错峰 1s，第二个请求实测 5.01–5.04s 完成，
  期望各自按自身 3s 完成）
- 发现路径：issue_120（SPEC delay fixture 由 Python 迁移 ALang）——Python
  版逐线程 sleep 天然并发，ALang 版实测串行化，迁移被迫中止。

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
| 同实例，两个重叠 sleep handler | 第二个 5.03–5.04s（= 第一个剩余 2s + 自身 3s，背靠背串行） |
| 同实例，park 期间派发即时 handler（/now） | 0.4ms 返回——派发本身未被阻塞 |
| 同实例，handler 改自旋 + `yield`（无 park） | 第二个仍 5.05s——可运行协程不释放派发时机 |
| 同实例，handler 发起流式响应后 park 写协程 | 同样 5.03s，且跨协程 streamWrite/streamEnd 上下文丢失（body 为空） |
| **两个独立实例**（同 handler、双端口） | 第二个 3.03s ✓ 并发完全正常 |
| 客户端并发无关性 | 客户端协程化请求已排除（a/b 均为 co） |

## 根因方向

`modules/http/http_adapter.cc` 每请求 handler 协程的派发泵（~889–890 行
"spawns a handler coroutine per request"）与 `inFlight` 计数（~675 行）的
配合：派发槽在**当前 handler 完成（或其 park 计时器到期）前不轮转**——
即时 handler 可在 park 窗口内插入，但第二个「会 park 的」handler 的
sleep 计时要等前一个 handler 的计时器走完才启动；自旋形态则表现为
事件循环泵被始终可运行的协程饿死。双模式设计注释（~657 行 legacy
single-worker vs parallel M:N）提示派发泵可能按单槽设计——需核对
parallel 形态下派发是否应随 handler park 立即轮转。备选根因：
CoroCompletionHub 计时器注册在已有 pending timer 时被排队。

## SPEC 引用

- §12.3.2（http.server）：SPEC 未言明单实例并发处理语义——**spec-ambiguous**，
  按所有者定案（文档化为「单实例顺序处理」限制，或修复为并发派发）；
  客户端超时契约（§12.3.3）以服务端并发为隐含前提（Python fixture 行为
  即并发）。
- §13.3/§24.3.1（调度/抢占）：自旋协程饿死事件循环泵与无信号抢占的
  既定差异相关联。

## 危害评估

- 服务端工作负载（长轮询、慢上游代理、限速响应）在单实例上被单个慢
  handler 完全串行化——吞吐塌缩为 1/并发数；
- 客户端超时语义失真：服务端排队时间计入响应时间，TimeoutError 归因困难；
- 测试基建：Python 逐线程 fixture 的既有语义（issue_120 的 §12.3.3 超时
  测试依赖）在 ALang 服务端无法复刻。

## 复现命令

```
timeout 120 bash tests/run.sh --test tests/http/test_http_server_concurrent_delay.al
# 预期（修复前）：FAIL，second-elapsed≈5.0s；修复后：CONCURRENT-DELAY-OK
```
