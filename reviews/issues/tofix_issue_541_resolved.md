# tofix_issue_541 — re/codec 对齐残留族：split 吞 UTF-8 错误、group(2^32) 截断、bytes.decode 放行 F5-F7

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_541_re_codec_alignment_residuals_20261219.md`

## 修复（三面）

1. **`re.split` 运行期错误不再吞**（`modules/re/re_adapter.cc`）：扫描循环的 `rc < 0`
   分支此前一律静默 break——非法 UTF-8 主体的 PCRE2 UTF 校验失败（第一次匹配校验、
   后续迭代 `PCRE2_NO_UTF_CHECK` 跳过）返回整段主体为一个元素，而 findAll/search/
   fullMatch/sub 对同一输入抛 `RegexError`。现与全族一致：非 NOMATCH 的负 rc 经
   `ThrowRegexRuntimeError` 抛 `RegexError`，NOMATCH 照常结束分割。
2. **`m.group(i)` 越界在 64 位域比较**（同文件四处）：`(int)intVal` 截断使
   `group(2^32)` 落回组 0 返回整段匹配； narrowing 前对 `> INT32_MAX` 抛
   `IndexError`（负值/非 int 的 TypeError 检查原样保留）。
3. **`bytes.decode` 拒绝 F5-F7 头**（`bytes_methods.cc`）：4 字节分支补
   `c0 <= 0xF4`（RFC 3629：F5-F7 是 > U+10FFFF 的非法头，此前放行）；strict 抛错、
   replace 出 U+FFFD，与 codec 的表一致（codec 侧 `Utf8SeqLen` 已按单字节处理
   F5-F7）。共享单表的重构（lang/common/utf8.h 与 codec 各持一份）作为后续候选，
   本单先闭合行为差。

## 守卫

- `tests/re/test_re_error_alignment.al`（审计方守卫，未改动）：split 与 findAll 对
  非法 UTF-8 主体都抛 `RegexError`、`group(4294967296)` 抛 IndexError/TypeError，转绿。
- `tests/codec/test_bytes_decode_utf8_table_parity.al`（审计方守卫，未改动）：
  `b"\xF5\x80\x80\x80".decode("utf-8")` 不再放行，转绿。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` `re` 行为节补条：运行期扫描错误全函数族统一抛
`RegexError`；`group` 越界抛 `IndexError`（64 位域比较）。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 两张守卫修复前 RED、修复后 PASS。
- re、codec、string 类目聚焦套件 `--fresh` 六轮全绿。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_re_error_alignment.al` PASS、
`test_bytes_decode_utf8_table_parity.al` PASS。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/re/test_re_error_alignment.al`、`tests/codec/test_bytes_decode_utf8_table_parity.al` 直跑通过；中英文 SPEC 同步。
