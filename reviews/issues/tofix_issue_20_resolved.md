# tofix Issue #20: `bytes` 注解/推断流程未全面接入

- **开发方修复**：2026-09-11
- **对应 issue**：`issue_20_bytes_annotation_wiring_20260910.md`（风险中/低；类型系统完整性问题，属后补类型的接线遗漏）
- **状态**：tofix（待审计方验收）

## 根因

`bytes` 是后补类型：运行时（`b"..."` 字面量、`.len`/`.byte()`/`.bytes()`、`GetSlotTypeFromName`
的返回路径校验）已齐备，但编译期注解链路有四处未接线：`ResolveTypeAnnotation` 没有 `bytes`
分支，varType=End 的变量注解零约束；`InferredType` 没有 Bytes 种类（字面量推断为 Unknown，
`matches` 缺少 bytes 分支而落入 else 放行一切），因此 `x : bytes = 5`/`= "s"` 静默通过。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.h` | `InferredType::Kind` 新增 `Bytes` |
| `lang/c/compiler/compiler.cc` | ①`ResolveTypeAnnotation` 补 `bytes → ConstType_bytes`（变量注解获得运行时约束）②`InferTypeFromExpr` 字面量映射补 `LiteralId_bytes → Bytes`（连带 `list[bytes]` 元素推断）③Name 分支补 bytes 注解变量的引用推断 ④`matches` 补 bytes → Bytes ⑤`ParamKindsString` 与 `ValidateTypeAnnotation` 的推断字符串渲染补 `bytes` |

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. 新守卫转正：`tests/type_annot/test_bytes_annotation.al`（`x : bytes = 5` 触发 exit 1，并报
   `type mismatch for variable 'x': expected 'bytes' but inferred 'int'.`）。
2. 正向伴随用例：`test_bytes_annotation_ok.al`（bytes 字面量通过、`.len` 断言、
   `list[bytes]` 按元素推断、字节下标断言，均 exit 0）。
3. 双路径覆盖：`x : bytes = "s"` 报编译错误（inferred 'str'）；返回路径本已接线，无回归。
4. 全量套件：759 项 / 753 过 / 6 失败，6 个失败全部是 issue #24 的 io stdin 用例（遗留，open）。
   SPEC 349/349。
