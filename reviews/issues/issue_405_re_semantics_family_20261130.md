# Issue #405: [re·中] re 语义家族（fullMatch 回溯缺口/零宽字节步进/错误码当无匹配/NUL/flags/group/purge）

- **分类**: re 模块
- **风险**: 中（匹配结果静默错误/切碎非法 UTF-8/病态模式永不抛错）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-07 审计方验收：NUL 形态随 ABI 整备闭合，六形态全部完成）

## 家族清单

1. `fullMatch`：首匹配非全文即返回 void（`a|ab` 对 "ab" 命中 `a` 后不回溯）——应用 PCRE2_ENDANCHORED 或整体重试语义。
2. 零宽匹配步进 `++startOffset` 按字节：`re.split("", "aé")` 在多字节字符内起配产出非法 UTF-8 片段；findIter 带 UTF 检查则中途静默停。
3. findAll/split/findIter 把匹配上限（MATCHLIMIT）/堆上限/UTF 错误码一律当"无匹配"静默截断返回——同输入 `sub` 却抛 RegexError（自相矛盾）；病态模式永不报错。
4. pattern/subject 经 PCRE2_ZERO_TERMINATED 消费：NUL 截断（VM 字符串可含 NUL）。
5. flags 非 int 静默 0、未知位丢弃、-1 全开；`compile` 后每个方法重编译（SPEC 承诺预编译 + 缓存），`purge` 为 no-op（SPEC 承诺清缓存）。
6. `group(idx)` 非 int 静默按 0、int64 截断（4294967296 → 0 绕过范围检查）；`groupDict` 键为 int 索引（SPEC 命名组待决策的错位面）。

## 修复方向

fullMatch 换 ENDANCHORED；零宽步进按 UTF-8 边界前进；错误码区分（上限/UTF 错误抛 RegexError，NOMATCH 才终止）；统一长度感知入口或拒绝 NUL；flags 校验；compile 缓存 compiled code（对象持有）+ purge 落实；group 参数严格化。守卫：六形态。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。七形态复核：六处修复、一处定论延后（ABI 缺口），代码提交见本节末尾。

## 验收记录（2026-12-07）

状态：resolved。延后的形态 4（pattern/subject 经 ZERO_TERMINATED 消费导致 NUL 截断）
随 `lang_module.h` 长度感知 ABI 整备闭合：

- pattern/subject 以（指针，字节长度）对传入 PCRE2——compile、match/search/fullMatch、
  sub/subn 的 substitute（text 与 replacement 双侧）、findAll/split 扫描循环全部去
  ZERO_TERMINATED；findIter 迭代器的 strdup 复制改为 malloc+memcpy 长度保真复制。
- 编译缓存键改为含字节长度的完整键（原 strlen 键对含 NUL 模式错并缓存项）。
- 匹配输出经长度感知 `MakeString` 返回；Match 对象的 `__text`/`string` 存全量 subject。
- VM 侧 `ConvertLangSlotToVmSlot` 字符串转换改为 strLen 权威（strLen 为 0 时回退
  strlen，手工构造槽位契约不变），否则长度感知输出在 VM 边界仍被截断。
- 验证：守卫 `tests/re/test_re_nul_payloads.al`（search/match/fullMatch/findAll/split/
  sub/subn/compile/findIter × NUL 载荷，13 断言）全绿；16 类目四轮聚焦回归（含 SPEC/UT/
  mem_suite）通过；SPEC 16.x re 章节新增长度语义段（zh/en）。

1. fullMatch 回溯：改为 PCRE2_ANCHORED|PCRE2_ENDANCHORED 整体匹配——PCRE2 在锚定区间内仍会尝试更短分支，`a|ab` 对 "ab" 经 "ab" 成功；原"未锚定首配 + 事后核对"形态在首配非全文时直接 void。
2. 零宽步进：split/findIter（模块级与 regex 对象级）的零宽推进改按一个完整 UTF-8 序列（非法字节单步，与 VM 解码器一致），`split("", "a中b")` 不再把多字节字符切成替换字节碎片。
3. 匹配上限/UTF 错误：match/search/fullMatch/split/findIter 的非 NOMATCH 失败（match limit、recursion limit、UTF 校验）抛 RegexError（.pattern/.position/.errorCode），不再当"无匹配"。
4. flags 校验：三处 flags 参数改为显式校验——非 int/负数抛 TypeError，未知位抛 TypeError（已知位 I/M/S/A/X）。
5. group 索引：非 int 或负数抛 TypeError（原静默按 0 返回整体匹配）。
6. purge/缓存：实现 (flags, pattern) 编译缓存——match/search/fullMatch/findAll/split/sub/subn 及 regex 对象方法经缓存取码（互斥锁全程持有，purge 不可能释放正在匹配的码）；findIter 保持私有编译（迭代器生命周期长于调用）；re.purge() 真正清空缓存。
7. NUL 截断：延后——模式与主串长度传递需要长度感知的 MakeString 槽位，而 `lang/api/lang_module.h` 是字节一致性校验的 vendored ABI 头，新增槽位属功能性 ABI 变更需单独提交；本批记录缺口，后续随 ABI 变更批次处理。

验证：守卫 `tests/re/test_re_semantics_family.al` 六形态全绿；聚焦回归 re+basic+SPEC 55/55 ×2 全绿。
