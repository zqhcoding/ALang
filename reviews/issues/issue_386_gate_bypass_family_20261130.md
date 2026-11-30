# Issue #386: [vm·高] 门控绕过家族（userinfo 冒号绕过/大小写不敏感 FS 绕过/解析失败回退 0.0.0.0）

- **分类**: 治理（net/fs 门控）
- **风险**: 高（deny 规则被拼写变体绕过；grant 意外放大到全接口绑定）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证（HostFromEndpoint 截断规则与 CanonicalizePath 无大小写折叠）；P1 批次）

## 家族清单

1. `HostFromEndpoint` 截 scheme/path 后在**最后一个冒号**处切 host：URL `http://allowed.example:x@127.0.0.1/`（userinfo 含冒号且无端口）被切出 `allowed.example` 判定放行，libhv 把 `@` 前解析为 user:password、连接 127.0.0.1:80。带端口形态不绕（切在端口冒号），故触发形状窄但确凿。
2. `CanonicalizePath`/规则匹配不折叠大小写：macOS APFS 等大小写不敏感 FS 上 `--deny-fs=<home>/Secrets` 对 `<home>/secrets` 不命中（weakly_canonical 保留原拼写）。
3. `tcpListen`/`udpBind` 的 `ResolveAddr` 失败回退 INADDR_ANY：门控判的是名字（如 `--allow-net-listen=localhost`），运行期 DNS 失败即绑 0.0.0.0 全接口；IPv6 字面量同型（按不可解析处理）。

## 修复方向

Host 判定先剥 userinfo（`@` 优先于冒号）；规则匹配与路径规范化在大小写不敏感 FS 上折叠大小写（平台探测或 stat 比对）；listen 绑定解析失败改为报错而非回退 0.0.0.0（或回退后按 0.0.0.0 重新过门控）。守卫：三形态矩阵（userinfo 带/不带端口、大小写 deny、解析失败绑定地址断言）。
