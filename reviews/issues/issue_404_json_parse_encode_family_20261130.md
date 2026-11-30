# Issue #404: [json·高] json 解析/编码家族（JSONC 尾逗号+注释/jsonc=false 松散/stringify 深度/modify 嵌套重复键/add 缺 value/col 字节/偏移错位/循环泄漏）

- **分类**: json 模块
- **风险**: 高（SPEC 自带示例的 JSONC 文档解析失败；stringify 深嵌套栈溢出；modify 改到 parse 不可见的条目）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. JSONC 预处理：尾逗号剥离只看后继空白，`{ "a": 1, // tail \n }` 的逗号后是 `/` 不剥离 → 剥注释后 cJSON 报错（SPEC scan 章示例文本即此形态）。
2. `jsonc=false`：cJSON 数字是 strtod 无语法检查（`1.`、`01` 通过）、字符串不查控制字节；64+ 位数字只消费 63 字符（严格模式误报尾随数据、宽松模式返回截断值）。
3. `stringify` 对容器递归无深度上限（parse 有 1000 界）：十万层嵌套原生栈溢出。
4. `modify` 只拒绝根级重复键（unsafe 标记在持有重复的节点上而检查只查 root）：嵌套重复键改到 parse"后写覆盖前写"不可见的条目。
5. `modify` 的 add 缺 value 静默插 null（set 有 hasValue 检查）。
6. `JSONDecodeError.col` 按字节计数（注释声称码位）；NaN/Infinity 报 `.position == 0`。
7. `edit/scan/locate` 偏移按名义 UTF-8 长度步进且 F5-FF 非法字节按 3 消费：含无效字节的文本 scan 偏移与 ALang 索引错位 → edit 改错片段。
8. 循环引用 ValueError 从迭代回调抛出：当前元素的 pin/registry 项泄漏（每失败一次泄漏一轮）。

## 修复方向

尾逗号剥离忽略注释区间；jsonc=false 走严格校验路径；stringify 深度上限（超限 ValueError）；unsafe 判定沿树传播；add 补 hasValue；col 码位计数 + NaN position；偏移与 VM 解码器一致；回调抛出走 RAII 释放。守卫：八形态。
