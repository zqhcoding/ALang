# Issue #251 — [coroutine/取消] 首次派发前的 cancel 注入绕过协程体 catch

- **类目**：coroutine / 取消语义
- **风险**：高（"创建即取消"形态协程直接故障，SPEC 承诺的 catch 捕获失效）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_co_cancel_before_first_dispatch.al 直跑绿 + ASan 轮绿；状态行 2026-11-16 审计对齐）
- **复验**：2026-11-02 在最新构建上复验通过，且**比初报更糟**：单协程"创建即取消"
  形态 15 轮中 6 轮失败（初报误判为确定性通过——样本不足）；"先跑 A 再创建即取消
  B"的两阶段形态 **15/15 确定性失败**（B 故障 + 主线程再次收到未处理的
  CancelledError）。高确定性形态存在，维持高风险。

## 现象（实测，确定性）

```al
function Sleeper(tag) {
  try {
    time.sleep(10)
    return "finished"
  } catch e {
    return "caught" + tag
  }
}
a = co Sleeper("A")
time.sleep(0.05)                  # 让 A 先跑起来
assert(a.cancel())
print(a.wait(5000))               # "caughtA" ✓

b = co Sleeper("B")
assert(b.cancel())                # B 从未获得首次派发
print(b.wait(5000))               # ✗ CancelledError 未捕获，B 故障
```

多取消形态 5/5 失败；先 `time.sleep(0.05)` 再取消则 5/5 通过。
SPEC §13.2.3 已补"保证要求目标已开始执行"的限定，但根因应修。

## 根因方向

取消标志按切片（slice）捕获（`slice.cc:249`），在派发入口注入
（`slice.cc:589, 1546-1550`）——协程从未派发时，注入发生在 try 帧
安装之前，handler 搜索看不到 catch。

## 修复方向

对"零派发即取消"的协程，将注入延迟到首个带可见 handler 的帧建立后
（或至少首条指令之后）；补"创建即取消"回归用例。
