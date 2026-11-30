# Issue #414: [socket/http·低] 网络模块 SPEC 对齐家族（端口校验/URL 边界/HEAD/重发/超时/头注入/静默丢参/资源上限）

- **分类**: socket/http 模块（SPEC 对齐批量）
- **风险**: 低（多数为契约细节；两处偏中：非幂等 POST 自动重发、头名 CRLF 未检）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P5 批次）

## 家族清单

1. 端口全程不校验：包装（70000→4464）/负值（-1→65535）/主机名形态误报 DnsError；SPEC 承诺 1-65535。
2. 相对/空 URL（`http.get("/x")`、`http.get("")`）按 libhv 默认打向 127.0.0.1:80（SPEC 承诺 URL 必带 scheme，应报格式错误）。
3. HEAD 响应恒 `Content-Length: 0`（body 在头序列化前被清空；RFC 9110 要求与 GET 同头）。
4. libhv 默认失败重试 1 次：响应阶段失败的 POST 被自动重发（timeout=10s 形态下成立）——非幂等请求重复提交。
5. 超时：uint16 秒截断（0.3→1s、65536→0 走默认、负值 UB）且 `.timeoutSec` 回读失真；连接期超时报 OSError 非 TimeoutError，connectTimeout 被 cap 至 10s。
6. 头名不做 CRLF 校验（值已校验）：`{"X\r\nInjected: 1": "v"}` 注入响应头。
7. `cert/key/verify/caBundle` 非法类型静默当缺省（`cert=bytes` 起了明文服务）。
8. staticFile：扩展名大小写敏感（IMG.PNG → octet-stream）、整文件读入内存、根下 FIFO 阻塞 handler、无 Range/条件请求。
9. `tcpRecv/tcpRecvBytes` 对非连接对象返回 void（同族 tcpSend/tcpClose 抛 TypeError）。
10. accept fd 无 close-on-exec（子进程继承连接）；udpBind 无条件 SO_REUSEADDR（wildcard 与具体地址可共存绑同端口）。
11. 错误路径 HttpContext/strdup 头泄漏（嵌套 park 拒绝抛出路径、超时 TypeError 路径）。
12. body 未按 charset/压缩解码（SPEC 承诺 U+FFFD 替换）；请求体大小/每请协程数量无上限。

## 修复方向

逐项按 SPEC 对齐；#4 默认禁自动重发（显式 opt-in）；#6 头名校验。守卫：每项一守卫（端口矩阵、URL 边界、HEAD 头、重发计数、超时回读、头注入负向、staticFile 矩阵）。
