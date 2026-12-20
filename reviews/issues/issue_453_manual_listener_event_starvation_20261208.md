# 453 — manual 监听器在连接churn 后间歇性 accept/数据投递饥饿

分类为原生模块并发（socket 事件投递）。风险为高。2026-12-08 登记，状态为 tofix，待开发方定位修复、审计方验收。2026-12-19 开发方复探：当前树（含 12-19 修复批次）守卫 `tests/socket/test_socket_manual_listener_after_churn.al` 默认模式直跑 PASS、单 worker（确定性放大器）5/5 PASS、强制并行 3/3 PASS，socket 类目聚焦套件除其他独立立案单的 RED 守卫外零失败；单 worker 确定性饥饿形态不再复现，批 1 bundle 验证轮在 Linux/Windows 主机补跑守卫与聚焦套件后由审计方复核定论。原立单号 #447 与同日 pty 写停放单重号（两会话独立取号），2026-12-10 迁移为 #453（#447 归 pty 写停放单）。

## 观测行为（实测）

manual 模式 `tcpListen` 的事件投递在「此前有连接开合churn」的上下文里间歇性饥饿，两个形状：

形状 A：协程 acceptor 先 park，客户端后连接——accept 正常唤醒交付连接，但随后
`tcpRecv(sc, 8)` 8 秒收不到客户端任何字节（客户端 `tcpSend` 已返回 5）：

```text
log=[connected, accepted, sent=5] -> recv 8s 超时（3/3 复现于守卫上下文）
```

形状 B：客户端先连接（进入 pending 队列），协程 acceptor 后 park——`tcpAccept(s, 8)`
超时，队列中已有的连接永不交付（隔离复现 1/3，间歇性）：

```text
[FRAMEREC] coro=2 pc=3 ... -> TimeoutError: tcpAccept timed out
```

同一二进制下，无前序 churn 的隔离探针三连通过（`connected, accepted, sent=5, got=5`），
判定为上下文相关的间歇性缺陷，非确定性时序参数问题。

补充定界（同日）：单 worker 轮（AL_CO_MN=0）放大该缺陷——同一守卫文件里 arm1-3 的
连接churn（拒绝连接、短连接收发后关闭）之后，后续手动监听器的数据流在单 worker 轮
确定性饥饿（arm4 recv 超时 3/3），而 default/forced-parallel/stress 轮通过；剔除前序
churn 后（无 churn 隔离）三模式全绿。双守卫拆分（validation 矩阵与 transfer 形状分离）
即按此定界落地，transfer 守卫保持零前序 churn。

## 影响面

manual 模式监听器的协程 acceptor 在有前序连接开合（拒绝连接、收发后关闭）的进程里
会间歇性丢事件：accept 饿死或 accept 后数据通道静默。默认（echo）模式监听器由适配器
自驱循环服务，未观察到该形状。该缺陷使并发 accept 与 server-close 竞态场景不可靠，
守卫侧已按可确定形状收窄（churn 形态落在 `tests/socket/test_socket_port_timeout_matrix.al`，
无前序 churn 的传输形状落在 `tests/socket/test_socket_transfer_edges.al`，本票登记时引用的
`tests/socket/test_socket_edges_matrix.al` 文件名已不存在；2026-12-16 补充
`tests/socket/test_socket_manual_listener_after_churn.al` 把同一进程内的前序 churn 与两个
饥饿形状固化为回归守卫），饥饿本身留本票。

## 根因方向

1. 适配器 `socket_adapter.cc` 的 one-delivery-per-park 门（1462-1488）与 accept 队列
   drain-first 路径（1659-1666）：先于 park 到达的连接走队列投递，读事件注册可能缺失
   （形状 B accept 超时）或投递的连接未重挂读事件（形状 A 数据静默）。
2. 前序连接的 close 唤醒可能消费了后续监听器的事件额度（门状态跨连接泄漏）。
3. 定位顺序：在 adapter 的 accept 交付点与 recv 挂起点打 AL_LOG_D 事件计数，对比
   churn 前后同一监听器的 event 计数；复现驱动用守卫上下文（先跑拒绝连接/短连接
   churn 再起 manual 监听器）。

## 复现命令

```bash
cd <checkout>
# 树内守卫（2026-12-16 起）：同一进程内先做拒绝连接/监听器开合/短连接 churn，
# 再覆盖形状 A（acceptor 先 park）与形状 B（连接先于 acceptor park）
output/bin/al tests/socket/test_socket_manual_listener_after_churn.al
# 单 worker 轮是确定性放大器（bash tests/run.sh --only socket 的对应轮）
# 形状 A 的守卫上下文：tests/socket/test_socket_port_timeout_matrix.al 的 arm1-3 churn
```

## 2026-12-20 Linux TSan 判据轮

TSan 构建定向三守卫零报告（upvalue-trigger/mn_chaos/park_swap，sysmon getenv 预热
修复 `4fa5fbf49` 后）；两张守卫暴露的 TSan 新形态立 #543。本单的 TSan 判据面记录
在此收口。
