# Issue #87 — [设计评审] json 整数 1e15 阈值致 int64 保真缺口

- **分类**: 设计评审（json 模块）——规格修订提案
- **风险**: 低-中（数据保真）
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 验收：所有者已定案并实现，守卫/探针转正）

## 复现测试用例

- 建议随修复补 GREEN 守卫于 `tests/json/`（本单落盘探针：`json.parse('{"a": 9007199254740993}')["a"]` 现为 float 9007199254740992）。

## 现象

- `json.parse('{"a": 9007199254740993}')` → `9007199254740992`（double 舍入，精度丢失 1）。
- SPEC 规则：整数 number `fabs(d) < 1e15` 时为 int，否则 float——阈值即精度上限（≈2^50，连 2^53 都不到）。

## 业界对照

| 实现 | 行为 |
|---|---|
| Python json | 任意精度 int，无损 |
| Go encoding/json | interface{} 默认 float64（同族），但提供 json.Number 无损路径 |
| ALang | 硬阈值 1e15，无任何无损路径 |

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §12.3.x json「整数 number → int：`fabs(d) < 1e15`」——规则本身明文，实现合规；本单是对该规则的修订提案。

## 危害

- int64 全域 JSON（雪花 ID、时间戳微秒、文件偏移）经 ALang round-trip 后值改变，且 int/float 类型静默翻转。

## 修订提案

阈值改为 int64 边界检测：`d >= -9.2e18 && d <= 9.2e18 && d == round(d)`（round-trip 无损）即产 int，超出才 float；SPEC 同步。与 #85 的错误位置改造可同提交（同模块）。
