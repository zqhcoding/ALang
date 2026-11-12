# Issue #283 — [stdlib/codec] codec.encode 在内嵌 U+0000 处截断（C-string 进参分期）

- **分类**: 标准库原生模块 / codec
- **风险**: **高**（违背 SPEC 16.17 latin-1 行「codepoints <= U+00FF write directly」
  的一对一语义；所有含 NUL 的字节序列构造路径被静默截断——WS 帧头长度字段、
  二进制协议、SHA-1 摘要等场景产出错误字节流而无任何报错）
- **日期**: 2026-11-13
- **状态**: open

## 现象（实测）

| 输入 | SPEC 16.17 要求 | 实际行为 |
|---|---|---|
| `codec.encode("A\x00B", "latin-1")` | 3 字节 `41 00 42`（一对一） | **1 字节 `41`**（首个 NUL 处静默截断） |
| `codec.encode("A\x00B", "utf-8")` | 3 字节 `41 00 42` | **1 字节 `41`** |
| `codec.encode(chr(0), "latin-1")` | 1 字节 `00` | **0 字节**（空 bytes） |
| `codec.decode(b"A\x00B", "latin-1")` | Platform note 已声明截断（规范内限制，不在本单范围） | `"A\0"`（len 2，符合 Platform note） |

NUL 之后的字节全部丢失且无报错。对比：字符串侧携带 NUL 完好（`"A\x00B"` len 3，
`b"A\x00B"` 字面量 len 3，bytes 拼接完好）——仅 codec 模块两条路径受影响。

## 环境

- 命令：`al tests/codec/test_codec_encode_nul.al`（release 构建，macOS arm64）
- 复现文件：`tests/codec/test_codec_encode_nul.al`（**当前为红**：按 SPEC 行为断言，
  修复前保持红——本单闭环后转绿）

## 根因

`modules/codec/codec_adapter.cc` 的进参分期丢掉了字节长度：

```cpp
LangSlot CodecEncode(LangModuleApi *api, LangSlot *args, int argc) {
  ...
  std::string utf8 = args[0].value.strVal;   // <-- const char* -> std::string
                                             //     走 C-string 构造，NUL 截断
```

ALang 字符串槽按长度携带内嵌 NUL（SPEC 10.1），而 `value.strVal` 是
NUL-terminated 视图；赋给 `std::string` 的隐式构造在首个 `\0` 处截止。utf-8 /
latin-1 / utf-16 / gb18030 各 encode 分支都消费这份已被截断的 `utf8`，故全部
编码路径同病。decode 侧的 `MakeString(out.c_str())` 是同一 C-string 家族，但
SPEC 16.17 的 Platform note 已将其声明为平台限制，本单不改其规范状态。

## 修复方向

按长度分期进参：读取字符串槽的真实字节长度（与 string 方法内嵌 NUL 修复、
socket 模块 `tcpSend` bytes 载荷修复同族），以 `(ptr, len)` 对构造
`std::string`（或直接传 span），消除 C-string 假设。附带建议：排查
`modules/` 其余以 `value.strVal` 直接构造 `std::string` 的进参点
（`grep -n "value.strVal" modules/*/*.cc`），同族分期一并修正。

## 复现测试

`tests/codec/test_codec_encode_nul.al`（已入套件，修复前红、修复后绿）：
latin-1 / utf-8 精确 hex 断言 + 一条 10 字节 WS 帧头形态的字节表构造
（`[0x81, 127, 0,0,0,0,0,1,0x11,0x70]`，64 位长度字段含 NUL——该形态的存在
正是 latin-1 一对一语义的消费方）。
