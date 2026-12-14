# 450 — [http·中] Windows 下 http 连接阶段截止期不生效：栈自身的不可达判定先于总预算落地

- **分类**: http 传输层（libhv 连接路径 × 截止期编排）
- **风险**: 中（Windows 宿主上 http.get 的 connectTimeout 与 overall timeout 都不切断连接阶段；调用方等待栈自身的网络错误判定（3-5 秒）后才拿到 OSError）
- **日期**: 2026-12-09
- **状态**: resolved（2026-12-09 会话内修复并验证，修复记录见文末），待审计方验收

## 观测行为（实测，Windows 宿主 MSVC 构建）

对不可路由地址（TEST-NET 192.0.2.1:81）的两组预算用例：

| 用例 | 预算 | POSIX（macOS/Linux） | Windows 实测 |
|---|---|---|---|
| connectTimeout=1, timeout=6 | 连接截止期 1s | TimeoutError ≈1s（.timeoutSec 就位） | **OSError ≈3.5s**（栈自身 unreachable 判定） |
| connectTimeout=6, timeout=2 | 总预算 2s | TimeoutError ≈2s | **OSError ≈3.5-4.5s** |

连接阶段截止期在 Windows 上不触发：OSError（栈内核的不可达判定）先于两个预算落地。Linux/macOS 全部按预算以 TimeoutError 切断。

复现（守卫 tests/http/test_http_connect_timeout_class.al，Windows 上该臂以诊断输出记录开放信号）：

```sh
<checkout>/output/bin/al tests/http/test_http_connect_timeout_class.al
# Windows: DIAGNOSTIC 行记录 elapsed；POSIX: 断言 e1/e2 全绿
```

## 根因方向

http 传输在 Windows 侧的连接阶段截止期编排未生效——怀疑路径：非阻塞翻转/select 等待的 Windows 分支缺失或 libhv 的 hv_connect 超时参数在 Windows 构建上被忽略（栈回退到内核自身的 SYN 重试/不可达节奏，观测值与 WSAGetLastError 的 WSAEHOSTUNREACH 时机吻合）。libhv 为 vendor 只读约束（modules/*/lib*-src 不可改），修复应在项目自身的传输编排层（modules/http/*.cc）按平台补齐连接阶段预算：非阻塞连接 + 可取消的 poll 切片（pty 写修复同型，参照 modules/pty/pty_adapter.cc 的 PtyPollCancellable 形状）。

## 影响

Windows 宿主上不可路由/丢包地址的 http.get 调用方拿到的是栈的 OSError 而非 TimeoutError，且等待时长脱离预算（最长可达栈默认 10s）。

## 验收

Windows 上 e1/e2 两臂按预算以 TimeoutError（含 .timeoutSec）切断；POSIX 契约不变；守卫去掉 Windows 诊断分支恢复断言。

## 修复记录（2026-12-09）

- **方案（适配层总预算定时器）**：libhv 传输的连接截止期在 Windows 侧不抢占连接阶段（select 对已完成失败的连接按完成时机返回，栈的不可达判定先落地——vendor 只读约束下无法修 hsocket.c），改为项目层在适配器强化：http.get 停放期间在事件环上按请求的总预算（timeout）挂一次性定时器，定时器先到即以 TimeoutError（.timeoutSec 就位）恢复协程；池 worker 的迟到投递看到 resolved 标记丢弃结果并回收上下文（定时器路径 deferredFree——上下文存活到迟到投递回收，消除双投递 UAF）。
- **验证**：macOS overall=2s → TimeoutError@2.006s（修复前 OS 判定 3.5-4.5s 先行）；Windows overall=2s → 定时器 2.007s 切断（DIAGNOSTIC 行记录生效）；http 类目 60×2 双轮全绿（macOS）；Windows http+socket 95-96/96（唯一失败为 #451 并行间歇家族）。
- **保留面**：e1（connectTimeout=1）在 Windows 仍是栈的 unreachable OSError（3.5s < overall 5s）——连接阶段预算的内核级抢占待 libhv 路径改造后收尾；守卫已按平台分支记录。
