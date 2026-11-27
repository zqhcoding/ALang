# Issue #335: [CLI/门控·高] udpSendTo 门控判定首槽句柄：目的 host 的授予永不命中、deny 清单可被绕过

- **分类**: CLI 能力门控（GateNativeCallStr 的 socket 分支参数下标 × `udpSendTo(handle, data, host, port)` 签名）
- **风险**: 高（门控运行下 `udpSendTo` 的 net.connect 判定取 `args[0]`——UDP 句柄对象渲染出的字符串——当作 host 检查：`--allow-net=<host>` 精确授予永不命中，**每一次门控内的 UDP 发送都被误拒**；而 `--allow-net`（全量）激活时 `--deny-net=<host>` 也因 host 串不匹配而失效，**目的 host 拒绝清单被绕过**）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。socket 分支对 `udpSendTo` 特判：net.connect 判定取 `args[2]`（目的 host），经 `HostFromEndpoint` 归一；`tcpConnect`/`dnsResolve`/监听族维持原下标。SPEC §20.3 主机规则补充判定资源说明。回归：`tests/SPEC/20_governance/3_capability_gates/test_capability_net_udp_destination.al`）

## 现象

`GateNativeCallStr` 的 socket 分支把 `udpSendTo` 与 `tcpConnect`/`dnsResolve` 归入同一分支，统一取 `argStr(0)` 当 host：

```cpp
if (fn == "tcpConnect" || fn == "dnsResolve" || fn == "udpSendTo") {
  const std::string host = HostFromEndpoint(argStr(0));   // 句柄对象，不是 host
```

`udpSendTo` 的签名是 `(handle, data, host, port)`，真正的目的地在 `args[2]`。

```bash
output/bin/al --permission --allow-net-listen=127.0.0.1 --allow-net=127.0.0.1 child.al
# child.al: udpBind("127.0.0.1",0) 后 udpSendTo(u,"x","127.0.0.1",port) —— CapabilityError（误拒）
output/bin/al --permission --allow-net-listen=127.0.0.1 --allow-net --deny-net=127.0.0.1 child.al
# 同上 child —— 发送成功（deny 清单失效）
```

## 影响

- 精确授予 net.connect 的门控运行里 UDP 发送全部不可用（fail-closed，功能受损）。
- 携带 `--allow-net`/`-A` 的运行中，`--deny-net=<host>` 对 UDP 目的地失效（fail-open，拒绝清单被绕过）。

## 根因方向

门控按 `(module, function)` 映射检查参数下标时，`udpSendTo` 的签名与其余 net.connect 函数不一致（首槽是句柄而非 host），映射表按第一槽取值的写法对签名变化不敏感。同族缺陷：fs.open 曾按函数名而非 mode 分类（已修）。

## 修复方向（已落地）

socket 分支拆出 `udpSendTo` 特例，net.connect 判定改为 `HostFromEndpoint(argStr(2))`；`CapabilityError.resource` 携带真实目的 host，审计事件行同样可观测。

## 复现

```bash
# 修复前：第 2 段误拒、第 3 段绕过；修复后四段断言全过
output/bin/al tests/SPEC/20_governance/3_capability_gates/test_capability_net_udp_destination.al
```
