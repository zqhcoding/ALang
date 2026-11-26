# Issue #41: SPEC http 模块：http.get `headers` 参数不存在 + "全阻塞"误标 + serve"永不恢复"限定

- **分类**：SPEC 一致性（原生模块 http）
- **风险等级**：高（参数表虚构）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC7

## 现象（基线 `78cdcb41` 验证）

### 1. http.get 的 `headers` 参数不存在
SPEC 函数总览（5869 行区段 @审计时）签名 `(url: str[, timeout: num[, connectTimeout: num[, headers: dict]]])`，参数表称 `headers | dict | void | 请求头字典（str→str，其他类型条目被跳过）`，并称"客户端函数通用，均为关键字参数，与位置参数等价"。

实现：`modules/http/http_module.cc` `kHttpGetArgNames[] = {"url", "timeout", "connectTimeout"}`，仅 3 参；post/put/delete/patch/head/options 均有 headers，唯独 get 没有（`http_adapter.cc` 的 TypeError 消息亦为三参形态）。

实测：`http.get(url, headers={...})` → `TypeError: native function has no parameter named 'headers'`。

### 2. §12.3.3 开头把客户端函数标为"双模式全阻塞"
5856 行区段："客户端请求函数与 `http.serve` 均为**双模式全阻塞**：在主协程…调用时阻塞主协程直到完成/进程退出"。与三处矛盾：同段后函数总览表七个客户端函数"模式"列均为 `双模式`；§12.3.0 定义 `双模式全阻塞` = "阻塞至进程退出（永不返回）…挂起让出且永不恢复"（客户端函数显然会完成返回）；§12.3.0 双模式清单仅 `http.serve` 标全阻塞。

### 3. "挂起后永不恢复"对 handler 模式不成立
§12.3.0/§13.7 称 `http.serve`"挂起让出且**永不恢复**"。实现：handler 模式下 libhv 线程收到请求后通过事件循环**逐请求唤醒** serve 协程执行 handler（`http_adapter.cc` 每请求创建 wakeup 并 CoroUnblock）。"永不返回"（不产生返回值）成立，"永不恢复"仅对 str/dict/void 数据模式成立。

## 复现

```bash
./output/bin/al -c 'import http
http.get("http://127.0.0.1:1/", headers={"A": "b"})'   # TypeError: native function has no parameter named 'headers'
```

## 修复方案建议（供开发者合入）

1. http.get 签名/参数表移除 headers，或标注"仅 POST/PUT/PATCH/DELETE/HEAD/OPTIONS 支持"（若决定补齐 get headers 则另立功能工单）。
2. 5856 行区段改为"客户端函数为双模式、http.serve 为双模式全阻塞"。
3. §12.3.0/§13.7 补注"handler 模式下 serve 协程会逐请求唤醒执行 handler（但不产生返回值）"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；socket 侧同类问题归 #40
