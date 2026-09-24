# tofix Issue #90: HTTPS 证书校验默认关闭且无开启途径

- **修复**: 2026-09-24
- **对应 issue**: `issue_90_https_verify_off_by_default_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

libhv 全后端 `SSL_VERIFY_NONE` 默认 + ALang 从不设置 `verify_peer`、
不暴露任何 TLS 选项：https 加密有效但服务器身份不可验证，MITM 可行。

修复（`modules/http/{http_module,http_hv,http_adapter}.cc/.h` +
`lang/c/vm/vm.h`）：

1. **全局默认校验开启**：模块 init 时以
   `hssl_ctx_init({endpoint=HSSL_CLIENT, verify_peer=1})` 固化全局 SSL
   上下文（openssl 路径无 ca_file 时自动 `SSL_CTX_set_default_verify_paths`
   装载系统信任库）。此前的惰性 `hssl_ctx_instance()`/`hssl_ctx_new(NULL)`
   路径产生的 VERIFY_NONE 上下文不再出现。
2. **kwargs**：七个动词（get/post/put/delete/patch/head/options）统一
   增补 `verify`（bool，默认 true）与 `caBundle`（str，CA 证书束路径，
   显式信任私签）。带任一参数的请求经 `hssl_ctx_new` 构造请求级上下文
   （`http_client_set_ssl_ctx` 挂接），同步与流式两条路径均在客户端
   销毁后释放该上下文（所有权归 worker，无泄漏）。
3. **类型化异常**：新增 `VerifyError`（MRO 父类 `ConnectionError`，
   `vm.h` ExceptionParent 表 + SPEC §27 目录/树同步）。libhv 同步客户端
   对 openssl 族握手失败返回 `NABS(SSL_get_error(...))`：显式 SSL 错误码
   （-1041/-1042/-1043）直接归类 `kHttpErrTls`；`SSL_ERROR_SSL`（=1，
   即证书校验失败类）表现为 `-1`，仅对 https scheme 归类（http 的 -1
   仍是 socket 错误）。异常附 `.peerHost`/`.peerPort`。
4. **SPEC §12.3.2**：概述段补「TLS 证书校验默认开启」契约 + verify/
   caBundle/VerifyError 行；http 异常表补 VerifyError 行。

## 验证记录（红方）

- 新守卫 `tests/http/test_tls_verify_default.al`（本地 openssl s_server +
  自签证书，无网络依赖；openssl 缺席时自跳过）全绿：
  默认请求 → VerifyError；`caBundle=cert` → 200；`verify=false` → 200。
- 既有 http 全目录 35 测试回归无失败（http 明文路径不受影响）。
- 本机无直连外网（curl https 超时，基线同栈），example.com 真实链路
  验证排期至 Linux/Windows 远程环境。

## 遗留（建议随阶段报告记录）

- `http.server` 侧 TLS（s_server 形态的服务端证书配置）未暴露 API；
  libhv 服务端默认同为 VERIFY_NONE（对客户端证书场景），当前无使用面，
  建议后续立规格补记。
