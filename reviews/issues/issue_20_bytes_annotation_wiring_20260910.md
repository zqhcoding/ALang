# Issue #20: `bytes` 为后补类型，注解/推断流程未全面接入（变量注解路径完全不校验）

- **分类**：类型系统完整性（后补类型接线遗漏）
- **风险等级**：中/低
- **日期**：2026-09-10
- **状态**：resolved（修复 `0906f870`：bytes 注解/推断全链路接线，守卫 `tests/type_annot/test_bytes_annotation.al` + `test_bytes_annotation_ok.al` 转正；台账见 `tofix_issue_20_resolved.md` 与 summary.md。2026-10-07 复核：Windows 双轮复跑两守卫全过，状态行同步）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 背景

`bytes` 是后补类型（`b"..."` 字面量、`.len`/`.byte()`/`.bytes()` API、`bytes.decode` 等运行时能力齐备，`type(b"x").name == "bytes"` 正确），但类型注解/编译期推断链路没有全面接入。

## 现象（实测证据）

| 用例 | 结果 | 判定 |
|---|---|---|
| `x : bytes = b"x"` | exit 0 | 正常（但属巧合，见根因） |
| `x : bytes = 5` | **exit 0**，x 是 int | 变量注解不校验 |
| `x : bytes = "s"` | **exit 0**，x 是 str | 同上 |
| `function f() : bytes { return b"x" }` | exit 0 | **返回路径已接线**（GetSlotTypeFromName 有 SlotBytes） |
| `function f() : bytes { return "s" }` | exit 1 TypeError | 返回路径校验正常 |

即：**返回注解路径已接入，变量注解路径与推断器未接入**。

## SPEC 引用

- §9.8 `bytes` 类型（运行时语义完整）；§3.3/§18.5 注解规则——bytes 应与其他内置类型同权。

## 源码证据（未接线点清单）

1. `lang/c/compiler/compiler.cc:314-332`（CompileTypeDecl 类型名→varType 映射）：**无 `bytes` 分支** → `varType = End`，变量无运行时类型约束。
2. `lang/c/compiler/compiler.cc:399-419`（InferredType::matches 已知类型映射表）：**无 `bytes`** → 落 else `return true`，初始化/赋值校验放行一切。
3. `lang/c/compiler/compiler.cc:456-473`（InferTypeFromExpr 字面量映射）：**无 `LiteralId_bytes`** → bytes 字面量推断为 Unknown（连带 `l : list[bytes] = [b"x"]` 的元素推断为 Unknown）。
4. 已接线对照：`lang/c/vm/vm.h:2011-2034` GetSlotTypeFromName **有** `bytes → SlotBytes`（故返回路径正常）。

## 危害

- `x : bytes = <任意值>` 零约束；`list[bytes]` 元素推断退化为通配——与 bytes 的其余 API 体验不一致。

## 修复方案建议（供开发者合入）

1. CompileTypeDecl 与带注解赋值分支的类型映射补 `bytes → ConstType_bytes`（并确认 InstDeclareVar/存储侧对 bytes 的运行时约束形态——与其他容器类型的处理对齐）。
2. `matches()` 映射表补 `bytes → Bytes`（InferredType 需补 Bytes kind，或在 Literal 推断处将 bytes 字面量映射到新 kind）。
3. `InferTypeFromExpr` 的 Literal switch 补 `LiteralId_bytes`。
4. 全流程排查建议：`grep -rn "ConstType_bytes\|LiteralId_bytes" lang/c/compiler/` 逐一核对是否所有类型系统入口都覆盖。
5. 验收标准（修复时补守卫）：`x : bytes = 5` / `x : bytes = "s"` 编译报错；`x : bytes = b"x"` 通过；`list[bytes]` 元素校验生效；全套件无回归。

## 关联

- 阶段 4 定案 F；#19（类型名合法性——本单是「合法名但流程未接线」的独立问题）
