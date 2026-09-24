# tofix Issue #85: json 模块诊断三合一（错误无位置 / 尾随宽松 / stringify 降级）

- **修复**: 2026-09-24
- **对应 issue**: `issue_85_json_diag_trailing_stringify_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

审计时三条形态全部成立；其中「尾随内容」与「.position extAttr」在
上游随后的 json 适配层重写中已部分处理（strict 模式尾随拒绝 + .position/
.line/.col/.doc 扩展属性 + B8 码点位置语义），但 `JSONDecodeError` 的
**消息文本**仍只有 `parse: invalid JSON`，且 stringify 的静默降级
（module → `{}`、function → null）原样保留。

修复（`modules/json/json_adapter.cc`）：

1. **消息带位置**：`ThrowJsonDecodeError` 组合
   `parse: invalid JSON at position N (line L, column C)`（N 为码点
   索引，L/C 为 1-based 行列，与 extAttrs 同源）。
2. **stringify 顶层严格**：顶层传模块命名空间/类实例（GetContainerKind
   为 0 的 plain object）或 function/iterator 时抛 `TypeError: stringify:
   value is not JSON serializable`——不再让 module 伪装成 `{}`；嵌套
   形态保持既有文档化降级（function → null、object 键跳过），与
   issue 修复建议「顶层抛错 + 嵌套 SPEC 定案」一致。
3. **SPEC §12.3 stringify 表**：补顶层严格规则与嵌套跳过语义；parse
   两行 JSONDecodeError 触发条件补消息位置格式。

## 定案说明（验收关注点）

- 尾随内容：SPEC 已定案「默认 jsonc=true 宽容（接受尾随非空白）、
  `jsonc=false` 严格拒绝」，实现与 SPEC 一致；守卫按 SPEC 改写为
  钉 strict 拒绝 + lenient 默认两条（原 RED 守卫只钉拒绝一种形态）。
- stringify 顶层严格/嵌套降级的不对称是刻意取舍：顶层错误立即暴露，
  嵌套静默降级保持向后兼容（SPEC 明文）。

## 守卫同步（tofix 流程内）

`tests/json/test_diag_fidelity.al`：第 27 行 `or` → `||`（Python 风格
连词在本实现下无法解析，同 #81 守卫勘误）；第 2 段按 SPEC 定案改写为
「strict 拒绝 + lenient 宽容」双断言。

## 验证记录（红方）

- 守卫转正全绿；`json.loads("[] extra", false)` 消息形如
  `parse: invalid JSON at position 3 (line 1, column 3)`。
- SPEC json 套件（native_json 三件）回归全绿。
