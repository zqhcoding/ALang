# Issue #31: SPEC §4.2 类型强制表：bool 行为虚构、列表行与"特殊行为"自相矛盾、比较表损坏行

- **分类**：SPEC 一致性（§4.2 强制规则表）
- **风险等级**：中高（规范给出与实现相反的运算结果。同节两条规范互斥）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项处理完成并关闭。实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC2

## 现象（三点，均在基线 `78cdcb41` 验证）

### 1. bool 算术行为虚构（实现为准）
SPEC §4.2 类型强制表（555 行 @78cdcb41）：

> | bool | bool | int | bool 参与算术时视为 0/1 |

实测 `true + true` → `TypeError: binary add const with unsupported type`（exit 1）。`BINARY_OP`（`lang/c/vm/vm.h`）与 `InstBinaryAdd` 均无 bool 分支，`SlotBool` 不在 `IsInt()`/`IsDouble()` 内。该行还与 §12.3.0/§12.3.4 中"bool 参数不视作 int"的说法不一致。

### 2. 列表行与"特殊行为"同节互斥（且遗漏 list+标量追加）
- 556 行：`| 其他类型 | 任意 | error | 对象、列表等不可参与算术 |`
- 563 行："列表拼接：`[1,2] + [3,4]` → `[1,2,3,4]`（仅 `+`，返回新列表）"

实现 `InstBinaryAdd`（`lang/c/vm/vm.cc`）有专门的列表分支：list+list 拼接新列表，list+标量追加单元素（实测 `[1,2]+3` → `[1, 2, 3]`）。追加行为在 SPEC 全文未记载。

### 3. 比较运算类型表损坏行
570 行为 `| int | float / float | int | 提升为 float 比较 |`：一行塞入两种组合，且列数错位，应为 `int|float` 与 `float|int` 两行。

## 复现

```bash
./output/bin/al -c 'x = true + true'          # TypeError，exit 1
./output/bin/al -c '<: [1,2] + 3'             # [1, 2, 3]（SPEC 未记载）
```

## 修复方案建议（供开发者合入）

1. bool 行改为"bool 参与算术 → error（需显式 `int(b)` 转换）"，或与 §12.3 统一说法后再实现 bool 0/1 算术（方向需所有者裁决；实测现状是 TypeError）。
2. "其他类型 error"行排除列表；列表行为改为"list+list → 拼接新列表；list+标量 → 追加单元素（仅 `+`）"。
3. 570 行拆分为两行规范表格行。
4. 同步核对 `tests/SPEC/4_operators/` 是否有断言固定了 bool 算术行为。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；优先级/措辞类归 #32；`bool` 在模块参数中的规定见 #42（math 节）
