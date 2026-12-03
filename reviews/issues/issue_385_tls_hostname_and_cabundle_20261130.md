# Issue #385: [http·致命] TLS 证书主机名从不校验；caBundle 加载失败静默回退系统信任库

- **分类**: http 模块（TLS 安全）
- **风险**: 致命（持有受信 CA 签发的 B 主机证书即可冒充 A 主机：链校验通过、无身份校验；钉死私有 CA 的调用在 bundle 加载失败时改用系统信任库继续请求）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `860885b7`）

## 现象

1. libhv `SSL_CTX_set_verify(ctx, mode, NULL)` 只做链校验；`SSL_set_tlsext_host_name` 只是 SNI。项目代码与 vendored libhv 全库均无 `SSL_set1_host`/`X509_VERIFY_PARAM_set1_host`。SPEC 承诺主机不匹配抛 VerifyError。
2. `hssl_ctx_new` 失败（caBundle 路径错误/非 PEM）时仅 `hloge` 后继续，client 回落模块全局上下文（系统信任库）：按 SPEC 应报错且不发请求。

## 影响

中间人与错误钉 CA 两个防护同时失效；错误还静默（仅内部日志）。

## 修复方向

每次请求按目标主机设置身份校验（X509_VERIFY_PARAM_set1_host 或 SSL_set1_host，IPv6/晶圆地址同型）；hssl_ctx_new 失败改为抛错（消息含 bundle 路径）且不发请求。守卫：本机 TLS 夹具（证书 CN=localhost）以 127.0.0.1 访问断言 VerifyError；坏 caBundle 路径断言抛错且无请求发出（服务端计数）。

## 修复记录（2026-12-03）

1. **主机名身份校验（项 1）**：每次 verify-on https 请求将 URL 主机钉进 SSL 上下文的 X509 verify param（`SSL_CTX_get0_param` + `X509_VERIFY_PARAM_set1_host`；IP 字面量走 `X509_VERIFY_PARAM_set1_ip_asc`，证书须有 iPAddress SAN）。默认请求按主机缓存上下文（系统信任库按请求加载代价高，LRU 上限 8）；caBundle 请求独立上下文同样钉主机。握手在 libhv 内完成，身份校验随链校验同时生效。
2. **caBundle 加载失败 fail-closed（项 2）**：上下文创建失败/主机钉不住 → 直接发 TLS 分类失败结果（VerifyError），请求发出前断开，不再回落系统信任库。adapter 对 `ERR_NEW_SSL_CTX` 细分消息文案。
3. 注意：后续 #386 会处理 URL userinfo 冒号别名主机（HUrl.host 已是 `@` 后真实主机，与本票身份校验一致）。

守卫：`tests/http/test_tls_hostname_verification.al`（五段：匹配主机 200 / IP 主机无 SAN 拒 / 外域证书冒充拒（受信链+错主题）/ IP-SAN 证书正向 200 / 坏 caBundle 路径报错且服务端零请求）。A/B：旧码第 2 段握手成功（冒充被接受）。焦点回归 `--only http` 四轮 48/48 全绿。
