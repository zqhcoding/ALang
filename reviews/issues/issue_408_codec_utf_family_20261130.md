# Issue #408: [codec·中] UTF 编码家族（F5-F7 头字节/无效字节的 U+FFFD 原始字节/latin-1 编码器/decode NUL 截断）

- **分类**: codec 模块（UTF-8/UTF-16/latin-1）
- **风险**: 中（非法序列按 SPEC 应替换却原样放行；编码输出混入错误编码单元）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-07 审计方验收：decode NUL 随 ABI 整备闭合，四形态全部完成）

## 家族清单

1. UTF-8 解码把 0xF5-0xF7 头字节当合法 4 字节序列（只查 F0 下限/F4 上限）：`F5 80 80 80` 原样通过——SPEC 承诺拒绝 >U+10FFFF 序列（约 78.6 万非法序列放行）；内置 `bytes.decode` 共享同一表，字节码同型。
2. `encode(s, "utf-16le"/"gb18030")` 对含原始无效字节的 str（readRaw 产物）把 U+FFFD 的 **UTF-8 字节** `EF BF BD` 写进 UTF-16/GB18030 输出（应写对应编码的 U+FFFD 单元/四字节形式）。
3. latin-1 编码器：孤立坏头字节按 `c & 0x07` 输出控制字节（应 `?`）；截断尾只出前导位；坏序列后继字节被 `i += seqLen` 吞掉。
4. `decode` 结果 `MakeString(out.c_str())`：含 U+0000 的结果截断（encode 侧 NUL 安全已修，往返不对称）。

## 修复方向

UTF-8 校验表按 VM 解码器规则对齐（F5-FF 非法）；替换字符按目标编码写出；latin-1 按完整序列校验逐字节替换；decode 提供长度感知输出（模块 API 能力，联动票 #415）或文档化截断。守卫：四形态（对 VM 内置 bytes.decode 的对齐矩阵同步）。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。四形态：三处修复、一处按规范文档化，代码提交见本节末尾。

## 验收记录（2026-12-07）

状态：resolved。形态 4（decode 结果 MakeString 截断）随 `lang_module.h` 长度感知
ABI 整备闭合：decode 输出改（data, len）形式返回，内嵌 U+0000 完整保留且槽位
strLen 记真实字节长度；VM 侧 `ConvertLangSlotToVmSlot` 字符串转换同步改为 strLen
权威（strLen 为 0 时回退 strlen），否则长度感知输出在 VM 边界仍被截断。
SPEC codec.decode 表行与平台说明改写为长度承载契约（zh/en），原截断说明删除。
验证：守卫 `tests/codec/test_codec_nul_roundtrip.al`（utf-8/utf-16le/latin-1 的
NUL 保留 + encode 往返字节级断言，12 断言）全绿；16 类目四轮聚焦回归通过。
原「按规范文档化截断」的处置撤销，改为真修复。

1. UTF-8 校验表：Utf8SeqLen 与 VM 解码器对齐——C2..DF 双字节、E0..EF 三字节、F0..F4 四字节，C0/C1（过长头）、F5-F7（超界头）与孤立续字节按单字节处理；`F5 80 80 80` 解出 4 个 U+FFFD、`C0 80` 解出 2 个（原整段原样放行）。bytes.decode 内置共享同一表。
2. UTF-16 编码器：输入含原始无效字节时输出目标编码的 U+FFFD 单元（fd/ff），不再把 UTF-8 替换字节 EF BF BD 写进 UTF-16 流。
3. GB18030 编码器：同一缺陷同修——无效字节位置输出 U+FFFD 的 GB18030 形式（84 31 A4 37）。
4. latin-1 编码器：完整序列校验（续字节必须 0x80-0xBF），无效字节逐字节输出 '?' 且单步推进——坏头不再按 `c & 0x07` 出控制字节、截断尾不再只出前导位、后继字节不再被名义序列长度吞掉。
5. decode NUL 截断：MakeString 为 C 串语义（vendored ABI），长度感知输出属功能性 ABI 变更（与 #405 的 NUL 传递同缺口），按规范文档化路线在 SPEC codec.decode 行记载截断行为与 bytes 往返替代。

验证：守卫 `tests/codec/test_codec_raw_invalid_family.al`（readRaw 喂原始无效字节 → 三编码输出字节级断言）全绿；聚焦回归 codec+SPEC 8/8 ×2 全绿。
