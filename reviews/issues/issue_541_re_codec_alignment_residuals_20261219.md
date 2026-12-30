# Issue #541: [re/codec·低] 对齐残留族：re.split 吞 UTF-8 错误、group(2^32) 截断回组 0、bytes.decode 放行 F5-F7

- 类别：re/codec 对齐
- 风险：低（同族已修语义的三处残留面）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_541.md）

## 现象（实测，macOS arm64 release）

1. `re.split("a", <坏 UTF-8 主体>)` 静默返回整串 1 片，而 findAll/search/fullMatch/sub/subn/findIter 全部抛 RegexError——ReSplit 扫描循环对 `rc < 0` 一律 break（`modules/re/re_adapter.cc` 注释自证首配带 UTF 校验）。
2. `m = re.fullMatch("(a)(b)", "ab")` 后 `m.group(4294967296)` 静默返回整体匹配 "ab"——票面点名的 int64→uint32 截断绕过仍在；`group("x")/(-1)/(0.5)` 已正确 TypeError。
3. `b"\xF5\x80\x80\x80".decode("utf-8")` 原样放行 4 字节（F6 同），而 `codec.decode` 对同载荷逐字节 U+FFFD——"bytes.decode 共享同一表"的断言对 F5-F7 不成立（C0/C1 已对齐）。

## 复现测试用例

`tests/re/test_re_error_alignment.al`（守卫已写入仓库，当前 RED：UTF-8 臂经自子进程断言 split 吞错）；
`tests/codec/test_bytes_decode_utf8_table_parity.al`（守卫已写入仓库，当前 RED：`bytes.decode passed an overlong sequence through`）。

## SPEC 引用

§14（re 错误语义统一：错误码一律抛 RegexError）；§13.6/codec 表（UTF-8 校验单一权威表）。

## 源码证据

`modules/re/re_adapter.cc` ReSplit 的 rc<0 break；`re_adapter.cc` group 的 uint32 截断比较；`lang/c/vm` 内置 bytes.decode 与 `modules/codec/codec_adapter.cc` 的校验表分叉。

## 修复方向

ReSplit 每步校验 UTF-8 状态（与首配同纪律）；group 边界比较前做 int64 域校验；bytes.decode 换用 codec 同一校验表（或共享实现）。
