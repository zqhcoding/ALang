# Issue #385: [http·致命] TLS 证书主机名从不校验；caBundle 加载失败静默回退系统信任库

- **分类**: http 模块（TLS 安全）
- **风险**: 致命（持有受信 CA 签发的 B 主机证书即可冒充 A 主机：链校验通过、无身份校验；钉死私有 CA 的调用在 bundle 加载失败时改用系统信任库继续请求）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证（全库无 SSL_set1_host/X509 主机检查；失败路径仅日志后继续）；P1 批次）

## 现象

1. libhv `SSL_CTX_set_verify(ctx, mode, NULL)` 只做链校验；`SSL_set_tlsext_host_name` 只是 SNI。项目代码与 vendored libhv 全库均无 `SSL_set1_host`/`X509_VERIFY_PARAM_set1_host`。SPEC 承诺主机不匹配抛 VerifyError。
2. `hssl_ctx_new` 失败（caBundle 路径错误/非 PEM）时仅 `hloge` 后继续，client 回落模块全局上下文（系统信任库）：按 SPEC 应报错且不发请求。

## 影响

中间人与错误钉 CA 两个防护同时失效；错误还静默（仅内部日志）。

## 修复方向

每次请求按目标主机设置身份校验（X509_VERIFY_PARAM_set1_host 或 SSL_set1_host，IPv6/晶圆地址同型）；hssl_ctx_new 失败改为抛错（消息含 bundle 路径）且不发请求。守卫：本机 TLS 夹具（证书 CN=localhost）以 127.0.0.1 访问断言 VerifyError；坏 caBundle 路径断言抛错且无请求发出（服务端计数）。
