# Issue #336: [http/门控·高] http.staticFile 门控归类为 net.connect 且无根包含：门控下误拒、根内符号链接可服务根外文件

- **分类**: http 模块（HttpStaticFile 路径包含 × GateNativeCallStr 的 http 动词表分类）
- **风险**: 高（调用边界把 `staticFile` 当 HTTP 动词用 `args[0]` 查 net.connect，而 `args[0]` 是请求 dict：`--allow-net=<host>` 的门控下**每个静态文件请求都被误拒**；同时 `rootDir` 内文件读取完全不走 `fs.read` 判定，且 `staticFile` 用原始 `stat`/`ifstream` 打开 `rootDir` + 词法归一化后的路径——**root 内指向根外的符号链接会把任意本地文件服务出去**）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。动词表移除 `staticFile`；模块对**解析后的服务文件路径**调用新的 `api->EnforceCapability(api, "fs.read", path)` 逐请求判定；新增无条件根包含检查（rootDir 与服务文件都经 weakly_canonical，前缀按分隔符匹配）与 NUL 拒绝，逃逸一律 404。SPEC §16.9 与 §20.3 fs.read 行同步。回归：`tests/SPEC/20_governance/3_capability_gates/test_capability_static_file.al`；`tests/http` 46 项全绿）

## 现象

```bash
output/bin/al --permission --allow-net=127.0.0.1 --allow-net-listen=127.0.0.1 server.al
# server.al: http.server + handler 调 http.staticFile(req, webroot)
# 每个静态文件请求：CheckNetHost(字典的字符串形式) → 永不命中授予 → CapabilityError → 500
```

且无论门控与否：

```bash
ln -s /etc/局部可达的任意文件 <webroot>/link.txt
# GET /link.txt → staticFile 词法归一化通过（段名不含 ..），直接 ifstream 读出根外文件内容
```

## 影响

- 门控运行下静态文件服务完全不可用（fail-closed，功能受损）。
- 非门控运行下，webroot 内的符号链接可以把宿主任意可读文件经 HTTP 服务出去（信息泄露）。
- URL 中携带 `%00` 时路径在系统调用边界截断，可能以静默方式服务与请求名不同的文件。

## 根因方向

staticFile 与 HTTP 客户端动词共用"取 args[0] 为 URL host"的门控映射，但其签名是 `(req: dict, rootDir: str)`，真正的资源（解码、归一化、目录 index 回退后的文件路径）在模块内部算出，调用边界无从判定——这类"模块内计算资源"的接口需要模块侧能力入口。路径包含只做了词法层，缺少符号链接解析后的根校验。

## 修复方向（已落地）

- 模块 API 新增 `CheckCapability`/`EnforceCapability`（见票 341 的同一批接口刷新）；`staticFile` 在打开前对最终路径调用 `EnforceCapability("fs.read", path)`：deny 抛 `CapabilityError`（`.resource` 为解析后的文件路径），audit 记事件行后放行。
- 无条件包含检查：rootDir 与服务文件都经 `weakly_canonical`，文件路径必须位于根前缀内，否则 404；`%00` 产生的 NUL 字节直接 404。
- 门控动词表移除 `staticFile`；静态预扫描将其映射为 `fs.read`（见票 338）。

## 复现

```bash
# 修复前：第 6/7 段（门控）误拒，第 4 段符号链接逃逸 200
# 修复后：8 段断言全过（200/404/门控/审计各形状）
output/bin/al tests/SPEC/20_governance/3_capability_gates/test_capability_static_file.al
```
