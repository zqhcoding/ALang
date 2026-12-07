# Issue #414: [socket/http·低] 网络模块 SPEC 对齐家族（端口校验/URL 边界/HEAD/重发/超时/头注入/静默丢参/资源上限）

- **分类**: socket/http 模块（SPEC 对齐批量）
- **风险**: 低（多数为契约细节；两处偏中：非幂等 POST 自动重发、头名 CRLF 未检）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-07，P5 批次；逐项处置见文末修复记录）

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

## 修复记录（2026-12-07）

1. **端口**：socket 侧（tcpConnect [1,65535]、tcpListen/udpBind [0,65535]、udpSendTo [1,65535]）此前批次已闭合；本批补 `http.server` 端口 `[0,65535]` TypeError（此前 `(int)intVal` 直传 htons，70000 包装绑定）。守卫 `tests/http/test_http_server_port_range.al`。
2. **URL scheme**：`HttpValidateUrl` 于 GET/POST/DoMethod（覆盖 put/delete/patch/head/options/request 全动词）入口校验 `http://`/`https://` 前缀与非空主机，违规 ValueError。守卫 `tests/http/test_http_url_scheme.al`（15 个负向 + 1 个放行对照）。
3. **HEAD Content-Length**：`HttpHvRespondRequest` 对 HEAD 预置 `Content-Length` 为 handler 响应体长度再清空 body（libhv `FillContentLength` 对已有头不覆盖；客户端解析器对 HEAD 置 F_SKIPBODY 不等待 body，服务端安全）。守卫 `tests/http/test_http_head_content_length.al`（Content-Length 镜像 + 空 body 面）。
4. **自动重发**：`req->retry_count/retry_delay = 0`（libhv `HttpRequest::Init` 预置 retry_count=1，send/recv 阶段失败后整请求静默重发一次）。显式 opt-in 需新增 API 面，未随本批引入；调用方自行重试即诚实语义，SPEC 记「客户端不做失败自动重发」。守卫 `tests/http/test_http_post_no_autoretry.al`：manual 监听器 accept 后不读即关（未读数据触发 RST），断言恰好 1 条连接。
5. **超时**：adapter 校验值域（负/0/NaN/inf/>65535 → ValueError，有限正数内进传输层）；ERR_TASK_TIMEOUT 分类保留（修回被误加负号的分支）；连接期超时 POSIX 以 `-ETIMEDOUT` 冒出，分类补映射 → TimeoutError(.timeoutSec)。**记录在案传输层约束**：libhv `http_client_connect` 将连接期硬性 cap 于 10s（`MIN(timeout*1000, DEFAULT_CONNECT_TIMEOUT)`），connectTimeout>10s 按 10s 生效；libhv `http_client_t` 对外不透明（成员定义在其 .cpp），无法经公开 API 自管拨号解除该 cap，记为 vendor 约束随 SPEC 说明。守卫 `tests/http/test_http_connect_timeout_class.al`（192.0.2.1 文档保留地址 + refused/Dns 对照）。
6. **头注入**：收集后逐对校验名/值无 CR/LF，违规先释放 strdup 对再抛 ValueError（异常路径免泄漏）。守卫 `tests/http/test_http_header_injection.al`（11 负向 + 放行对照）。
7. **TLS 形参严格类型**：`HttpVerifyKwArgs` 对 present+非 void 槽位强制 bool/str（verify=1/caBundle=42 → TypeError）；`http.server` cert/key 同法（cert=bytes 此前静默起明文监听）。守卫 `tests/http/test_http_kw_types.al`。
8. **staticFile**：扩展名匹配 strcasecmp（IMG.PNG → image/png）；读前 stat 门限 S_ISREG（FIFO/设备 → 404，不阻塞 handler）。整读内存与无 Range 为返回 dict 契约的形态约束，记录于 SPEC 未改。守卫并入 `tests/http/test_http_kw_types.al` 之外的 staticFile 既有矩阵（行为面无破坏）+ MIME/类型断言在 `test_http_server_body_cap.al` 服务面复核。
9. **tcpRecv/tcpRecvBytes 非连接对象**：`SocketContext` 新增 `kind`（0=conn/1=tcp listener/2=udp handle）；recv 族对 kind!=0 或无 `__closed__` 标记的对象抛 TypeError（closed 保留幂等 void）；udpSendTo/udpRecvFrom 同法要求 kind==2。守卫 `tests/socket/test_socket_recv_family_types.al`。
10. **close-on-exec / SO_REUSEADDR**：`SocketTcpAccept` 改 accept4(SOCK_CLOEXEC)（macOS 无 accept4，accept+fcntl FD_CLOEXEC 等价路径），Windows 分支 `SetHandleInformation(..., HANDLE_FLAG_INHERIT, 0)`；`SocketUdpBind` 移除无条件 SO_REUSEADDR（SPEC 记 POSIX bind 契约，EADDRINUSE）。守卫 `tests/socket/test_socket_udp_no_reuseaddr.al`；CLOEXEC 行为面无法经 AL 守卫断言（记录于票）。
11. **错误路径泄漏**：嵌套 park 拒绝（CoroBlockWithCleanup 于 nestedNativeDepth 抛出）路径——http 侧 ctx 无引用计数且 worker 持裸指针，新增 `HttpContext::cancelled`：GET/POST(两处)/DoMethod 捕获后置 cancelled 再抛，HttpOnResponse 见 cancelled 自行释放；流式路径捕获后直接 HttpContextFree（worker 的 shared_ptr 保证 stream state 存活）；`HttpServerServe` 捕获后走 cancel-time abandon 语义。socket 侧既有 try/catch 释放 park 引用（先前批次已闭合）。
12. **body 解码与上限**：`HttpUtf8Sanitize`（非法序列→U+FFFD，含 overlong/surrogate/>U+10FFFF 拒绝）应用于 `.body` 与 `.json()` 输入，`.bytes()` 保持原始字节；str 视图 NUL 截断语义记入 SPEC（完整字节走 bytes）。服务器限流：待处理队列 ≥256 → 503；声明 Content-Length >64MB → 413（handler 不执行）；chunked 无声明长度的累积为传输层形态，记录在案。守卫 `tests/http/test_http_server_body_cap.al`（64MB+1 → 413 且 handler 未运行）；U+FFFD 守卫 `tests/http/test_http_body_utf8_replace.al`。

验证：`bash tests/run.sh --only http,socket --fresh --with-suites` 四轮全绿（131/131、97/97、96/96、96/96 + SPEC 438 全绿 + UT/mem suite）；SPEC zh/en 同步（socket recv 族 TypeError 行、accept close-on-exec 行、udpBind SO_REUSEADDR 契约段、http 前言 URL/重发/CR-LF/限流、参数表超时值域与连接期 10s 约束、异常表 ValueError 行、HEAD Content-Length、server port/cert 行、staticFile 类型与 MIME 行）。
