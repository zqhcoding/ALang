# Issue #386: [vm·高] 门控绕过家族（userinfo 冒号绕过/大小写不敏感 FS 绕过/解析失败回退 0.0.0.0）

- **分类**: 治理（net/fs 门控）
- **风险**: 高（deny 规则被拼写变体绕过；grant 意外放大到全接口绑定）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `d0409d8e`）

## 家族清单

1. `HostFromEndpoint` 截 scheme/path 后在**最后一个冒号**处切 host：URL `http://allowed.example:x@127.0.0.1/`（userinfo 含冒号且无端口）被切出 `allowed.example` 判定放行，libhv 把 `@` 前解析为 user:password、连接 127.0.0.1:80。带端口形态不绕（切在端口冒号），故触发形状窄但确凿。
2. `CanonicalizePath`/规则匹配不折叠大小写：macOS APFS 等大小写不敏感 FS 上 `--deny-fs=<home>/Secrets` 对 `<home>/secrets` 不命中（weakly_canonical 保留原拼写）。
3. `tcpListen`/`udpBind` 的 `ResolveAddr` 失败回退 INADDR_ANY：门控判的是名字（如 `--allow-net-listen=localhost`），运行期 DNS 失败即绑 0.0.0.0 全接口；IPv6 字面量同型（按不可解析处理）。

## 修复方向

Host 判定先剥 userinfo（`@` 优先于冒号）；规则匹配与路径规范化在大小写不敏感 FS 上折叠大小写（平台探测或 stat 比对）；listen 绑定解析失败改为报错而非回退 0.0.0.0（或回退后按 0.0.0.0 重新过门控）。守卫：三形态矩阵（userinfo 带/不带端口、大小写 deny、解析失败绑定地址断言）。

## 修复记录（2026-12-03）

1. **userinfo 冒号绕过（项 1）**：`HostFromEndpoint` 在端口冒号切分前先剥 authority 的 userinfo（最后一个 `@` 之前全剥，RFC 3986 userinfo 不允许裸 `@`，取 rfind 安全）；带/不带端口形态均按 `@` 后真实主机判定。libhv/HUrl 同样按 `@` 后主机连接，判定与连接一致。
2. **大小写变体绕过（项 2）**：`CanonicalizePath` 在大小写不敏感卷上将结果整体折叠为小写——卷敏感性按最近存在祖先目录探测（stat 原拼写 vs 大小写翻转拼写，比较 dev+ino；Windows 直接视为不敏感），结果按目录缓存（上限 256 全清）。规则与操作路径两侧同走此函数，比较一致。探测不可判定（无字母成分）视为敏感（fail-closed）。
3. **listen 解析失败回退（项 3）**：`SocketTcpListen`/`SocketUdpBind` 对 `ResolveAddr` 失败改为返回 -2（沿用 udpSendto 约定），adapter 映射 DnsError（"host resolution failed"），不再静默绑 0.0.0.0。显式 `0.0.0.0`/IP 字面量路径不变；空主机名现在报 DnsError（原绑全接口）。IPv6 字面量在 IPv4 listen 套接字上按解析失败报 DnsError（IPv6 监听支持是独立特性缺口，票据记录于此）。

守卫：`tests/safety/test_safety_gate_bypass.al` + `safety_child_net_host.al`（userinfo 带/不带端口 DENIED、user@allowed 正控、大小写 deny 变体 + 精确拼写正控 + 门外正控（大小写敏感卷自跳过）、不可解析 listen → DnsError + 可解析正控）。A/B：旧码第一段判 decoy 名放行（无 DENIED）。焦点回归 `--only safety,socket` 全绿。
