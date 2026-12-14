# Issue #37: SPEC 容器方法示例 11 处照抄即 NameError / 输出错（§8.7/§10.5/§11.3）

- **分类**：SPEC 一致性（示例质量）
- **风险等级**：中（权威示例无法运行；reduce 输出注释错误）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项完成；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §D

## 现象

标识符大小写敏感（SPEC 概述中有声明）。以下示例定义与调用名不一致，照抄会报 `NameError: not defined symbol`（基线 `78cdcb41` 实测验证同构代码）：

| 位置 | 定义 | 调用 |
|---|---|---|
| §8.7.19 | `function Double(x)` | `arr.map(double)` |
| §8.7.20 | `function IsEven(x)` | `arr.filter(isEven)` |
| §8.7.21 | `function Add(a, b)` | `arr.reduce(add)` / `arr.reduce(add, 10)` |
| §8.7.22 | ——（`isPositive` 全章未定义；`double` 在该独立示例中未定义） | `arr.filter(isPositive).map(double)` |
| §10.5.14 | `function DoubleVal(k, v)` | `d.map(doubleVal)` |
| §10.5.15 | `function IsEven(k, v)` | `d.filter(isEven)` |
| §10.5.16 | `function SumAll(a, b)` | `d.reduce(sumAll, 0)` |
| §11.3.12 | `function AddPrefix(x)` | `s.map(addPrefix)` |
| §11.3.13 | `function StartsWith1(x)` | `s.filter(startsWith1)` |

输出/数据错误：

- §8.7.21 `<: arr.reduce(add, 10)   # 16（带初始值）`。函数名修正后实测为 25（10+1+…+5；实现以 args[1] 为初始累加器，对全部元素做折叠）。
- §8.7.14 `<: arr2.sum()  # 4.0`。实测输出 `4`：`<:` 的浮点默认格式对整数值不带 `.0`。同型输出注释问题在 §4.1.1 等处也存在，可在同批统一核对。
- §11.3.13 集合字面量漏引号：`s = {1, 2, 10, 3}`（int 集合）却做字符串 filter（`x[0] == "1"`）并断言 `r.contains("1")`/`contains("10")` 为 true。int 成员做下标访问会抛运行时错误；即使类型可行，`set.filter` 保留原成员，按 §11.1"int 1 与 string \"1\" 不同成员"规则，断言必然为 false。示例显然是为字符串集合 `{\"1\", \"2\", \"10\", \"3\"}` 而写。

## 复现

```bash
./output/bin/al -c 'arr = [1,2,3]
function Double(x) { return x * 2 }
<: arr.map(double)'    # NameError: not defined symbol: 'double'
```

## 修复方案建议（供开发者合入）

1. 9 处调用名统一为与定义一致的 PascalCase（或反向统一为 camelCase 定义）；§8.7.22 补 `IsPositive` 定义。
2. reduce 注释改 `# 25`；`# 4.0` 改 `# 4`（或在 §4.8.1 统一声明浮点输出格式后全文核对）。
3. §11.3.13 集合字面量补引号。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；浮点输出格式问题同见 #37 附注（§4.1.1 批量核对）
