# Issue #405: [re·中] re 语义家族（fullMatch 回溯缺口/零宽字节步进/错误码当无匹配/NUL/flags/group/purge）

- **分类**: re 模块
- **风险**: 中（匹配结果静默错误/切碎非法 UTF-8/病态模式永不抛错）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. `fullMatch`：首匹配非全文即返回 void（`a|ab` 对 "ab" 命中 `a` 后不回溯）——应用 PCRE2_ENDANCHORED 或整体重试语义。
2. 零宽匹配步进 `++startOffset` 按字节：`re.split("", "aé")` 在多字节字符内起配产出非法 UTF-8 片段；findIter 带 UTF 检查则中途静默停。
3. findAll/split/findIter 把匹配上限（MATCHLIMIT）/堆上限/UTF 错误码一律当"无匹配"静默截断返回——同输入 `sub` 却抛 RegexError（自相矛盾）；病态模式永不报错。
4. pattern/subject 经 PCRE2_ZERO_TERMINATED 消费：NUL 截断（VM 字符串可含 NUL）。
5. flags 非 int 静默 0、未知位丢弃、-1 全开；`compile` 后每个方法重编译（SPEC 承诺预编译 + 缓存），`purge` 为 no-op（SPEC 承诺清缓存）。
6. `group(idx)` 非 int 静默按 0、int64 截断（4294967296 → 0 绕过范围检查）；`groupDict` 键为 int 索引（SPEC 命名组待定案的错位面）。

## 修复方向

fullMatch 换 ENDANCHORED；零宽步进按 UTF-8 边界前进；错误码区分（上限/UTF 错误抛 RegexError，NOMATCH 才终止）；统一长度感知入口或拒绝 NUL；flags 校验；compile 缓存 compiled code（对象持有）+ purge 落实；group 参数严格化。守卫：六形态。
