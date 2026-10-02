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

**vm:debug 日志取证（2026-10-02，probe5 + AL_LOG_LEVEL=verbose）进一步收窄**：
重叠窗口内 `HttpProcessQueuedRequests` 的派发 post **及时入队且被处理**
（32.823 入队 → 同毫秒 `draining 1 posted callback(s)` → invoke →
readyQueue=1，被调 handler 协程已生成），驱动也在 `totalInsts=0` 下反复
进入 blocking RunEventLoop（25ms parallelKick 节奏）。但 handler 协程自报
的进入时刻 = 前一 handler 完成边界（3.0048）——**被调协程在 ready 队列中
滞留 ~2s 未被 worker 取走**。根因收窄至 M:N 调度器的取队/协助拓扑
（readyQueue_ 与 sched_->globalQueue 的归属、协程 id 与日志线程映射待
做），而非 post 泵或派发闸门。http_adapter 派发泵（~893 行）与
RunCoroUntilDone 的 stall 路径均已排除。

**风险约束**：M:N 调度器为 stage 7.5 楔死/双跑事故高发区（#104/#111/#114
先例）——修复须在协程 id 映射的 traced 会话中定位取队缺口，并以
watchdog + stress 矩阵 + probe 矩阵全量验证后落地；不接受盲改。

修复方向：① RunCoroSlice/worker 取队路径对 readyQueue_（主线程本地队列）
与 sched 队列的可达性核查——确认为何 worker 空闲时主线程 readyQueue 中的
READY 协程 2s 未被消费；② 或派发时改入 sched_->globalQueue（跨线程可达）；
③ 修复后以本单守卫 + conc_probe 矩阵 + 全量 stress 三轮验证。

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
