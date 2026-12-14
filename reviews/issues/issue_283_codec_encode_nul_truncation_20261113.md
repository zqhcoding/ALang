# Issue #283: [stdlib/codec·高·resolved] codec.encode 在内嵌 U+0000 处截断（进参按 C-string 传递）

- **分类**: 标准库原生模块 / codec
- **风险**: **高**。违背 SPEC 16.17 latin-1 行「codepoints <= U+00FF write directly」
  的一对一语义；所有含 NUL 的字节序列构造路径被静默截断。WS 帧头长度字段、
  二进制协议、SHA-1 摘要等场景会产出错误字节流，且没有任何报错
- **日期**: 2026-11-13
- **状态**: resolved（2026-11-13 开发方修复 `3501d26b`：`LangSlot` 增 `strLen`
  尾域，VM 边界传递改为长度保全拷贝（版本 3→4，§20.1 规则③），codec.encode 经
  `(ptr, len)` 消费；同族 fs/socket/pty str 边界传递一并翻转，SPEC 各行本就承诺
  按字节写入。复现守卫转绿 + 聚焦四轮全绿。详见 `tofix_issue_283_resolved.md`）

## 现象（实测）

| 输入 | SPEC 16.17 要求 | 实际行为 |
|---|---|---|
| `codec.encode("A\x00B", "latin-1")` | 3 字节 `41 00 42`（一对一） | **1 字节 `41`**（首个 NUL 处静默截断） |
| `codec.encode("A\x00B", "utf-8")` | 3 字节 `41 00 42` | **1 字节 `41`** |
| `codec.encode(chr(0), "latin-1")` | 1 字节 `00` | **0 字节**（空 bytes） |
| `codec.decode(b"A\x00B", "latin-1")` | Platform note 已声明截断（规范内限制，不在本单范围） | `"A\0"`（len 2，符合 Platform note） |

NUL 之后的字节全部丢失且无报错。对比：字符串侧携带 NUL 完好（`"A\x00B"` len 3，
`b"A\x00B"` 字面量 len 3，bytes 拼接完好）。只有 codec 模块的两条路径受影响。

## 环境

- 命令：`al tests/codec/test_codec_encode_nul.al`（release 构建，macOS arm64）
- 复现文件：`tests/codec/test_codec_encode_nul.al`（**当前为红**：按 SPEC 行为断言，
  修复前保持红——本单完成后转绿）

## 根因

`modules/codec/codec_adapter.cc` 的进参边界传递丢掉了字节长度：

```cpp
LangSlot CodecEncode(LangModuleApi *api, LangSlot *args, int argc) {
  ...
  std::string utf8 = args[0].value.strVal;   // <-- const char* -> std::string
                                             //     走 C-string 构造，NUL 截断
```

ALang 字符串槽按长度携带内嵌 NUL（SPEC 10.1），而 `value.strVal` 是
NUL-terminated 视图；赋给 `std::string` 的隐式构造在首个 `\0` 处截止。utf-8 /
latin-1 / utf-16 / gb18030 各 encode 分支都消费这份已被截断的 `utf8`，故全部
编码路径都受影响。decode 侧的 `MakeString(out.c_str())` 是同一 C-string 家族，但
SPEC 16.17 的 Platform note 已将其声明为平台限制，本单不改其规范状态。

## 修复方向

按长度传递进参：读取字符串槽的真实字节长度（与 string 方法内嵌 NUL 修复、
socket 模块 `tcpSend` bytes 载荷修复同族），以 `(ptr, len)` 对构造
`std::string`（或直接传 span），消除 C-string 假设。附带建议：排查
`modules/` 其余以 `value.strVal` 直接构造 `std::string` 的进参点
（`grep -n "value.strVal" modules/*/*.cc`），同族的边界传递一并修正。

## 复现测试

`tests/codec/test_codec_encode_nul.al`（已入套件，修复前红、修复后绿）：
latin-1 / utf-8 精确 hex 断言 + 一条 10 字节 WS 帧头形态的字节表构造
（`[0x81, 127, 0,0,0,0,0,1,0x11,0x70]`，64 位长度字段含 NUL——该形态的存在
正是 latin-1 一对一语义的消费方）。

## 2026-11-13 开发方处置（strLen 长度传递贯通，resolved）

**修复形态（本单方向：按长度传递进参）**：截断涉及两处环节，仅改 adapter 无法修复：

1. **VM 边界（真根因）**：`ConvertVmSlotToLangSlot` 以 `strdup(str->c_str())`
   传递，首个 NUL 字节即丢字节，且 `LangSlot` 无长度字段可查。修复：边界传递改
   `malloc(len+1)+memcpy`（缓冲区仍 NUL 终止，`strlen` 消费方行为零变化），
   `LangSlot` 尾部增 `size_t strLen`（16→24 字节），`LANG_MODULE_API_VERSION`
   保持 1（预发布冻结，未发布无兼容约束）。`ApiMake*` 全员零初始化尾域，
   `ApiMakeString` 设 `strlen`；反向 `ConvertLangSlotToVmSlot` 保持 strlen 语义
   （模块可手工构造字符串槽，`api_probe_mod.cc` 即是实例；尾域不受信任）。
2. **codec**：encode 载荷与编码名经 `LangSlotStrLen` 以 `(ptr, len)` 对传递，
   五条编码路径单点修复；decode 侧 Platform note 维持规范现状。
3. **同族翻转（SPEC 行为本就承诺按字节写入，实现对齐）**：fs 写路径 ×4
   （file.writeBytes/file.write/writeFile 含异步拷贝路径/appendFile）、
   `socket.tcpSend` str 分支、`pty.write` str 分支（双平台）。

**明确不翻转（余留记录，均另行跟踪）**：`os.spawn write`（#224 决议固定了
文本契约，并固定 shape 5 的现状）；`http.post` str body（签名只有 str，没有
bytes 路线；异步生命周期的接线另案）；`re` subject / `json.parse` 入参（文本语义域）；
`LangNcValue` native-class 构造传递（独立结构体）。

**SPEC 同步**：§20.3 结构体图 + `LANG_SLOT_STRING` 条目、§20.6 所有权规则
（长度保全副本 + `(ptr, len)` 传递纪律 + `LangSlotStrLen`）、§19「16 字节」
表述、§20.1 版本号、`tcpSend` 行 str/bytes 均按长度（fs/pty 条款 SPEC 本已
承诺，实现此前违背，无需改行）。

**验证**：复现守卫转绿（latin-1/utf-8 精确 hex + WS 帧头形态）+ 同族守卫
三件（`test_fs_write_str_nul.al` / `test_socket_tcp_send_str_nul.al` /
`test_pty_write_str_nul.al`）+ `test_fs_writefile_void.al` TODO 解除
（str `"a\0b"` 3 字节断言落地）；聚焦套件 `--only codec,fs,socket,pty --spec`
四轮 100/100、100/100、99/99、28/28 全绿；全量构建 rc=0，clang-format 清洁。
详见 `tofix_issue_283_resolved.md`。
