# Issue #85: json 模块诊断的三类问题：错误无位置、尾随内容宽松、stringify 静默降级

- **分类**: 内置模块（json）诊断与保真
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 审计方验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/json/test_diag_fidelity.al` — RED 守卫（三段断言全部失败）。

## 现象（对照 Python json 惯例）

| 子项 | ALang 现状 | Python 对照 |
|---|---|---|
| 1. 错误定位 | `JSONDecodeError: parse: invalid JSON`，无任何位置信息 | `Expecting value: line 1 column 1 (char 0)` |
| 2. 尾随内容 | `json.loads("[] extra")` 静默返回 `[]` | `Extra data: line 1 column 4 (char 3)` |
| 3. stringify 降级 | `stringify(模块)` 得到 `{}`（伪装成空 dict）；`stringify(函数)` 得到 `null` | `TypeError: Object of type module is not JSON serializable` |

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §12.3.x json 表（parse/loads、stringify/dumps 行）；SPEC 未规定以上三种形态。第 2、3 项属未定义行为，第 1 项属诊断质量。

## 源码证据

- `modules/json/json_module.cc:14-30`（模块注册处）；消息组装与 stringify 降级在 json_adapter（cJSON 包装层）。

## 危害

- 大文档 JSON 错误无法定位（错误消息只有 invalid JSON 一句）。
- 截断或多文档 payload 静默通过，存在数据完整性风险。
- 模块或函数误入 stringify 时输出 `{}`/`null`，序列化结果看似合法实则丢数据。

## 修复建议

1. JSONDecodeError 消息带 offset（`parse: invalid JSON at offset N`，cJSON 的 get_error_ptr 有 position 可取），并加 `.position` extAttr。
2. parse 严格化：尾随非空白时报错（与 NaN/Infinity 严格拒绝同一策略）。
3. stringify 顶层遇模块、函数或原生句柄抛 TypeError；嵌套形态可保持 null 或丢弃，但需 SPEC 定论。
