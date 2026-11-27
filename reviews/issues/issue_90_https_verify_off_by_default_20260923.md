# Issue #90: [安全/设计评审] HTTPS 证书校验默认关闭且无开启途径

- **分类**: 内置模块（http）安全默认 / 设计评审
- **风险**: 高。TLS 加密存在，但服务器身份无法验证，HTTPS 流量可被中间人截获或篡改
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 审计方验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- 静态证据链（无网络依赖，可复核）：
  1. `modules/http/libhv-src/ssl/openssl.c:34` `int mode = SSL_VERIFY_NONE;`（默认），`:69` 仅当 `param->verify_peer` 时启用 `SSL_VERIFY_PEER`；mbedtls.c:53 / gnutls.c / appletls.c 同样默认关闭。
  2. `grep -rn "verify|hssl" modules/http/{http_hv,http_adapter,http_context,http_module}.cc` → 零命中：ALang 从不设置 `verify_peer`，也未暴露任何 TLS 选项（无 caBundle/insecure/verify 参数）。
- 运行时建议守卫（修复后已写入仓库）：对自签证书主机请求必须抛 ConnectionError/VerifyError；当前行为 = 请求成功（RED）。

## 现象

SPEC §12.3.2 写道：`libhv 已启用 WITH_OPENSSL=ON，http:// 与 https:// URL 均透明支持（含 TLS）`。TLS 加密确实生效，但是：

1. 证书链与主机名校验默认关闭（libhv 全后端 `VERIFY_NONE` 默认 + ALang 零设置）；
2. API 没有任何开关可以打开校验（7 个动词的 kwargs 仅 url/timeout/connectTimeout/body/headers/chunkCb）。用户想安全都做不到，除非修改库。

## 业界对照

| 实现 | 默认 | 关闭方式 |
|---|---|---|
| Python requests/httpx | verify=True（系统信任库）| 显式 verify=False（被 lint 工具警告）|
| Node fetch/undici | 校验开启 | 显式 rejectUnauthorized=false |
| Go net/http | 校验开启 | 显式 InsecureSkipVerify |
| **ALang http** | **校验关闭** | **无途径开启** |

## SPEC 引用

- `A_LANG_SPECIFICATION.md` 行 6146（http 概述「透明支持（含 TLS）」）。该处没有声明校验语义（spec-ambiguous），实现选择了最危险的一侧。

## 危害

任何 `https://` 请求（含 `http.post` 传 body/凭据的场景，如 SPEC 示例中的 OpenAI API 调用）都可被同一网络中的攻击者用伪造证书实施中间人攻击（MITM），加密没有身份验证便形同虚设。这是与业界安全惯例差距最大的一条。

## 修复建议

1. 默认开启校验：http 模块初始化 libhv 客户端时设置 `verify_peer=1`（ca 默认用系统信任库，openssl 路径已有 `SSL_CTX_set_default_verify_paths` 作为保底）；
2. kwargs 增补 `verify`（bool，默认 true）与可选 `caBundle`。关闭校验必须显式选择退出（opt-out），与 Python/Node/Go 同形；
3. SPEC §12.3.2 补「证书校验默认开启」契约，并规定校验失败抛 typed 异常（建议挂 ConnectionError 或新 VerifyError）；
4. 同步核验 `http.server` 的 TLS（hssl server 参数）语义。
