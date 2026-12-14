# Issue #38: SPEC §9 字符串/切片章：dict.slice 签名失实、strict decode 异常类错、杂项

- **分类**：SPEC 一致性（字符串/切片）
- **风险等级**：中（typed-catch 会被错误类名误导）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项完成；实现修复或 SPEC 刷新已合入，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC5/§E

## 现象（均在基线 `78cdcb41` 验证）

### 1. §9.7 声称字典支持 `.slice(start, end, step)`
SPEC §9.7（4057 行区段 @审计时）："字符串、列表、字典还提供 `.slice(start[, end[, step]])` 方法，与下标语法功能等价但可链式调用"。实现：dict.slice 仅接受键列表（`lang/c/vm/vm.cc:3281` `TypeError: dict.slice() requires a list of keys argument`；实测 `d.slice(1, 3)` 抛 TypeError、`d.slice(["a","c"])` 正常）。§10.5.13 自己也只记载键列表形式，同一份文件内两处说法互相矛盾。

### 2. §9.8.2 strict decode 异常类错标
SPEC（4120 行区段）：`b.decode("utf-8", "strict")` "无效字节抛 `RuntimeError`"。实现抛 `ValueError`（`lang/c/vm/vm.cc:2369`）。§27.5.6 中 ValueError = "参数值非法"，与语义吻合。文档错类名会直接导致 `catch e : RuntimeError` 过滤失配。

### 3. fs.readBytes 交叉引用处有相同错误
§12.3.6 fs.readBytes 边界情形（7281 行区段）："用 `.decode()` 转 str，非法 UTF-8 时抛 ValueError"。这与 §9.8.2 默认 replace 语义矛盾（默认不抛，U+FFFD 替换；实测 `b"\xFF\xFE".decode()` 不抛）。并入本单一起修。

### 4. 杂项
- §9.6.2 注意段（3849 行区段）以冒号结尾但后无示例（编辑残留悬空句）。
- §11.3.12 `"item_" + x`（x 为 int）混拼示例与 §4.2"不自动拼接"的说法冲突。随 issue #16 的裁决统一复查（本单不单独处理）。

## 复现

```bash
./output/bin/al -c 'd = {"a":1,"b":2,"c":3}
<: d.slice(1, 3)'    # TypeError: dict.slice() requires a list of keys argument
./output/bin/al -c 'try { b"\xFF".decode("utf-8", "strict") } catch e { <: type(e).name }'   # ValueError
```

## 修复方案建议（供开发者合入）

1. §9.7 改为"字符串、列表还提供 `.slice(start[, end[, step]])`；字典的 `.slice(keys_list)` 见 §10.5.13"。
2. §9.8.2 `RuntimeError` 改 `ValueError`；fs.readBytes 处改为"默认 replace 模式（U+FFFD 替换）；需严格校验用 `decode(\"utf-8\", \"strict\")`（抛 ValueError）"。
3. 删悬空冒号或补示例；#16 裁决后同步 §11.3.12 示例。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；异常类名族另见 #34/#48/#49
