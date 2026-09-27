# tofix_issue_90 — HTTPS 证书校验默认关闭且无开启途径（已验收）

- **来源**: issue_90_https_verify_off_by_default_20260923.md
- **根因**: libhv 全后端默认 VERIFY_NONE（openssl.c:34 等），模块对 verify_peer 零设置且 API 无任何 TLS 选项
- **修复**: 客户端默认 verify_peer=1；verify（bool 默认 true）/caBundle 关键字参数覆盖全部七动词；校验失败抛 VerifyError（MRO 父类 ConnectionError/OSError，.peerHost/.peerPort）；服务端 TLS http.server(host, port, handler, cert=, key=) 仅 https 监听（1a44a7a0）；SPEC §12.3.2 契约刷新（默认开启 + 显式 opt-out 语义）
- **验证**: tests/http/test_tls_verify.al 运行时三态实测（自签证书默认拒绝 / caBundle 信任后 200 / verify=false 豁免）+ 双轮 1012/1012
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_90_resolved.md 闭环。
