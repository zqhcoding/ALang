# Issue #404: [json·高] json 解析/编码家族（JSONC 尾逗号+注释/jsonc=false 松散/stringify 深度/modify 嵌套重复键/add 缺 value/col 字节/偏移错位/循环泄漏）

- **分类**: json 模块
- **风险**: 高（SPEC 自带示例的 JSONC 文档解析失败；stringify 深嵌套栈溢出；modify 改到 parse 不可见的条目）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，守卫与 json 聚焦回归通过）。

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

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。八形态复核：七处修复、一处经实测定论为既有契约，代码提交见本节末尾。

1. JSONC 尾逗号：剥离前瞻改为跳过空白与注释（行注释到行尾、块注释到闭标记），`{ "a": 1, // tail \n }` 现可解析。
2. jsonc=false 松散：新增双模式共享的 token 校验器——数字字面量按 JSON 文法（拒绝 `01`、`1.`、`1e`、`1.2.3`、`+1`、`1e2e3`），字符串内裸控制字节拒绝；cJSON 的 strtod 松散面被前置校验闭合。
3. stringify 深度：编码器深度上限 1000（与 parse 一致），超限抛可捕获 ValueError。
4. modify 嵌套重复键：Walk 记录根到目标的节点链，链上任一 unsafe 节点即拒绝编辑（"document contains duplicate keys on the edit path"），不再改到 parse 后写覆盖不可见的条目。
5. add 缺 value：对象与数组 add 均要求 value（缺省抛 JsonEditError），不再静默插 null。
6. 错误位置：JSONDecodeError 的 col 按码点计数（UTF-8 序列一步，非法字节单步），NaN/Infinity 拒绝位置指向 token 起始。
7. 偏移映射：BuildCpMap 的序列长度表与 VM 解码器对齐（F5-FF 非法引导、C0/C1 过长头、孤立续字节按单字节步进），多字节文档的 scan/locate 偏移与 ALang 字符串索引一致。
8. 循环引用泄漏：编码回调改走"记录异常、停止迭代、迭代返回后再抛"的契约路径（api 迭代回调禁止跨边界抛出），每轮失败的 pin/registry 清理恢复正常，50 连轮无累积。

验证：守卫 `tests/json/test_json_parse_encode_family.al` 八形态全绿；聚焦回归 json+basic+SPEC 53/53 ×2 全绿。
