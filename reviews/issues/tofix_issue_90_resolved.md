# tofix_issue_90: HTTPS 证书校验默认关闭且没有开启途径（已验收）

- 来源: issue_90_https_verify_off_by_default_20260923.md
- 根因: libhv 在所有后端上默认 VERIFY_NONE（openssl.c:34 等），模块完全没有设置 verify_peer，API 也没有提供任何 TLS 选项。
- 修复: 客户端默认 verify_peer=1。verify（bool，默认 true）和 caBundle 两个关键字参数覆盖全部七个方法。校验失败抛 VerifyError，MRO 上的父类是 ConnectionError 和 OSError，带 .peerHost/.peerPort 属性。服务端 TLS 用 http.server(host, port, handler, cert=, key=)，只监听 https（1a44a7a0）。SPEC §12.3.2 的契约同步刷新：默认开启，并定义了显式关闭的语义。
- 验证: tests/http/test_tls_verify.al 实测三种运行状态（自签证书默认拒绝 / caBundle 信任后返回 200 / verify=false 时豁免），连续两轮 1012/1012 全绿。
- 验收: 2026-09-27 审计方验收通过。按 §3.2.1 的流程重命名为 tofix_issue_90_resolved.md，本单结束。
