# tofix Issue #90: HTTPS 证书校验默认关闭且无开启途径

- **修复**: 2026-09-24（客户端校验默认开启）；2026-09-27 增补 **服务端 TLS**（遗留项清零）
- **对应 issue**: `issue_90_https_verify_off_by_default_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

libhv 全后端 `SSL_VERIFY_NONE` 默认 + ALang 从不设置 `verify_peer`、
不暴露任何 TLS 选项：https 加密有效但服务器身份不可验证，MITM 可行。

## 客户端（2026-09-24）

1. **全局默认校验开启**：模块 init 以
   `hssl_ctx_init({endpoint=HSSL_CLIENT, verify_peer=1})` 固化全局 SSL
   上下文（openssl 路径自动装载系统信任库）。
2. **kwargs**：七个动词（get/post/put/delete/patch/head/options）增补
   `verify`（bool，默认 true）与 `caBundle`（str，CA 证书束路径）；带
   任一参数的请求构造请求级上下文，同步/流式两条路径均在客户端销毁后
   释放。
3. **类型化异常**：新增 `VerifyError`（MRO 父类 `ConnectionError`）。
   libhv 同步客户端的 SSL 失败码（-1041/-1042/-1043）直接归类；
   openssl 族握手失败经 `SSL_get_error` 返回 `SSL_ERROR_SSL`（=1）→
   `-1`，仅对 https scheme 归类（http 的 -1 仍是 socket 错误）。
4. **SPEC §12.3.2**：概述 + 异常表 + §27 目录/树。

## 服务端 TLS（2026-09-27，issue 修复建议 4 落实）

`http.server(host, port, handler[, cert, key])` 增补可选 `cert`/`key`
（PEM，必须成对，否则 `TypeError`）：提供后该端口**仅以 https 监听**
（libhv `newSslCtx` + `setPort(-1, port)`，上下文所有权归 server，
stop 时释放）；证书/私钥加载失败在构造点同步抛 `OSError`。明文服务
路径不变。SPEC §12.3.2 概述 + server 表行 + 详述节同步。

## 验证记录（红方）

- `tests/http/test_tls_verify_default.al`（本地 openssl s_server + 自签
  证书）：默认 → VerifyError；caBundle → 200；verify=false → 200。
- `tests/http/test_server_tls.al`（新增）：http.server(cert=, key=) 的
  https 监听——caBundle 请求 200 + body 往返、默认校验 VerifyError。
- 既有 http 全目录回归无失败；全量套件 1012/1012 + SPEC 379/379 双轮。
- 本机无直连外网（curl https 超时，基线同栈），example.com 真实链路
  验证排期至 Linux/Windows 远程环境。
