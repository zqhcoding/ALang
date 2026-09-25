# tofix Issue #87: [设计评审] json 整数 1e15 阈值致 int64 保真缺口

- **修复**: 2026-09-24
- **对应 issue**: `issue_87_design_json_int64_fidelity_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

两层问题：

1. **阈值**：parse 侧 `fabs(d) < 1e15` 附加条件把 int64 范围内的整数
   推给 float（类型翻转）；encode 侧（json_adapter FormatNumber 与
   json_edit FormatDouble）同样以 1e15 为整数渲染上限。
2. **深层（issue 提案未覆盖）**：cJSON 所有数字经 strtod 成 double，
   超过 2^53 的整数字面量在阈值检查之前就已丢失低位——单改阈值只会
   得到「类型是 int、数值仍错」的更危险形态。issue 的
   `9007199254740993` 探针在纯阈值方案下依旧失真 1。

修复（`modules/json/json_adapter.cc` + `json_edit.cc`）：

1. **原始数字文本保真**：parse 前扫描文本，把超过 2^53 且在 int64 范围
   内的纯整数字面量替换为带唯一 marker 的字符串字面量（marker 经
   strstr 冲突检查，字符串字面量内部永不替换——JSON 键恒为引号串，
   number token 只出现在值位置），cJSON 解析后在槽位重建时还原为
   int64。替换输出带 subToSrc 位置映射，strict 模式尾随检测与错误
   offset 均映射回用户原文；替换后解析失败时回退原文本重新解析，保证
   错误位置不受影响。
2. **阈值定案**：parse/encode 全部改为 int64 边界判定
   （`-2^63 <= d < 2^63` 且 d == floor(d) → int），去掉 1e15；
   超出 int64 才产 float（`12345678901234567890` → float，SPEC 明文）。
3. **SPEC §12.3**：类型映射表改为「int64 范围整数为 int；超过 2^53 的
   整数字面量按原始数字文本精确还原（雪花 ID round-trip 无损）；
   非整数 number 与超出 int64 的数值为 float」。

## 验证记录（红方）

- 新守卫 `tests/json/test_int64_fidelity.al`：snowflake ±值、int64 min、
  小整数、小数、stringify 精确位串、parse∘stringify 无损往返、超出
  int64 → float，全绿。
- 边界：错误位置对含大整数的文档仍指原文（pos=30 探针）；strict 尾随
  大整数拒绝位置正确（pos=3）；lenient 默认保持宽容；文档中出现
  marker 字样的字符串不会误还原（marker 唯一化 + 仅值位置替换）。
- SPEC json 套件回归全绿。
- 既有钉同步：tests/json/test_json_edge_cases.al Test 6/7（1e15 阈值
  断言改为 int64 边界语义：within-int64 为 int、超出才 float）。

## 遗留

`json.scan/locate/edit/modify` 文本级编辑 API 的数值格式化已同步
int64 边界；其文本重排对 >2^53 字面量的逐字节保真由 FormatDouble 渲染
路径保证，未做文本替换（编辑 API 以原文为准，无 strtod 环节）。
