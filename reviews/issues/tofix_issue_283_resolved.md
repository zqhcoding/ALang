# tofix_issue_283: codec.encode 内嵌 U+0000 截断：改为经 LangSlot 的 strLen 字段贯通长度信息

- **对应 issue**: `issue_283_codec_encode_nul_truncation_20261113.md`
- **状态**: **resolved（2026-11-13 开发方修复 + 聚焦回归全绿）**：复现守卫
  `test_codec_encode_nul.al` 转绿（latin-1/utf-8 精确 hex + 10 字节 WS 帧头
  形态）+ 同族 str 分期翻转守卫三件全绿（fs/socket/pty，见下）+ 聚焦套件
  codec,fs,socket,pty + SPEC 四轮 100/100、100/100、99/99、28/28 全绿
- **修复提交**: `3501d26b` fix(codec): preserve embedded NUL through length-aware native string staging
- **日期**: 2026-11-13

## 根因（双重截断链）

截断发生两次，仅改 adapter 无法修复：

1. **VM 边界分期**（真根因）：`ConvertVmSlotToLangSlot`（lang/c/vm/module_api.cc）
   以 `strdup(str->c_str())` 分期字符串参数——ALang 字符串按长度携带内嵌 NUL
   （SPEC §10.1），`strdup` 在首个 NUL 字节处停止，**字节在此已丢失**；且
   `LangSlot` 无长度字段，native 侧无从取得真实长度。所有 VM→native 分期
   路线（CallNative/CallMethod/回调/GetAttr）均经过该单点。
2. **Adapter 消费**：`codec_adapter.cc` 的 `std::string utf8 = args[0].value.strVal`
   走 C-string 构造二次确认截断。utf-8/latin-1/utf-16/gb18030 各 encode 分支
   消费同一份已截断副本，全部路径同病。

issue #224（os.spawn 审计）当日已附带记录本问题（codec.encode 存在同族 NUL 截断，
另行跟踪）；SPEC 16.17 latin-1 行「codepoints <= U+00FF write directly」
一对一语义与 fs/pty 各自的「str 按字节写入」条款此前即被实现违背。

## 修复内容

**LangSlot 增 `strLen` 尾域（16→24 字节，`LANG_MODULE_API_VERSION` 保持 1）**——
预发布阶段版本号冻结于 1，不随布局变更递增；与编译器
`Constant::strLen` 既有约定同型（`strLen != 0` 权威，`0` 回退 `strlen`）：

- `lang/api/lang_module.h`：尾域 + `LangSlotStrLen()` 静态内联访问器 +
  版本递增注释；
- `lang/c/vm/module_api.cc`：分期改 `malloc(len+1)+memcpy`（缓冲区仍 NUL
  终止——`strlen` 消费方行为**完全不变**，仅多出被 strlen 隐藏的字节），
  `strLen` 记录真实字节长度；`ApiMakeString` 设 `strLen = strlen`（入参
  C-string 有界），其余 `ApiMake*` 局部量 `= {}` 零初始化（消除手工构造
  槽位的未初始化尾域类）；`ConvertLangSlotToVmSlot` **保持 strlen 语义**
  并注明原因——模块可手工构造 `LANG_SLOT_STRING` 槽（错误扩展属性、
  `CallFunction` 实参，`tests/native_module/api_probe_mod.cc` 即实例），
  其 `strLen` 为未初始化垃圾值，反向消费 strlen 才安全；
- `modules/codec/codec_adapter.cc`：encode 载荷与两处编码名经
  `LangSlotStrLen` 以 `(ptr, len)` 对分期；decode 侧不动（`MakeString`
  出参截断为 SPEC 16.17 Platform note 规范内限制，本单不改其规范状态）。

**同族 str 分期翻转（SPEC 行为本就承诺按字节写入，实现对齐）**：

- `fs_adapter.cc` ×4：`file.writeBytes` / `file.write` / `fs.writeFile`
  （协程路径 `malloc+memcpy` 异步拷贝自动随之 NUL 安全）/ `fs.appendFile`
  的 str 分支 `strlen` → `LangSlotStrLen`；顶层 `fs.writeBytes` 保持
  bytes-only（SPEC 明文）；
- `socket_adapter.cc`：`tcpSend` str 分支翻转 + 旧「str 按 C-string 长度」
  注释更新；
- `pty_adapter.cc` / `pty_adapter_win.cc`：`pty.write` str 分支翻转
  （POSIX 异步路径 `malloc(len)+memcpy` 拷贝自动随之安全）。

**明确不翻转**（同族范围的余留记录）：`os.spawn write` str 分支（#224 决议
固定文本契约，`writeBytes` 重载为二进制路线，`test_os_spawn_edges.al`
shape 5 维持现状）；`http.post` str body（str-only 签名无 bytes 路线、异步
lifetime 改动较深，另案）；`re` subject / `json.parse` 入参（文本语义域）；
`LangNcValue` native-class 构造传参（独立结构体，另行跟踪）。

## SPEC 同步（SPEC_zh.md + SPEC_en.md）

- §20.3：结构体图增 `strLen` 尾域 + 权威面说明（VM 分期参数槽权威；
  手工构造槽回退 strlen）；`LANG_SLOT_STRING` 条目更新；
- §20.6：所有权规则改为「长度保全副本传入」，规则 2 增
  `(ptr, len)` 分期纪律与 `LangSlotStrLen`，规则 4 增 `MakeString`
  C-string 有界注记（decode 平台限制指针）；
- §19 设计要点「16 字节 LangSlot」表述更新；§20.1 版本号 3→4；
- `socket.tcpSend` 行「bytes 按长度发送（含 NUL）」→「str/bytes 均按
  长度发送（含 NUL）」（fs/pty 行为条款 SPEC 本已承诺，无需改动）。

## 新增守卫

- `tests/fs/test_fs_write_str_nul.al`：writeFile 同步路径 / 协程异步拷贝
  路径 / appendFile / file 对象 write+writeBytes 四形态，精确 hex 断言；
- `tests/socket/test_socket_tcp_send_str_nul.al`：str 含 NUL 回显往返 +
  返回发送字节数断言（strlen 路线返 1，现返 5）;
- `tests/pty/test_pty_write_str_nul.al`：返回字节数断言（权威分期契约；
  子终端 NUL 回显不断言——ConPTY 输入解析器可能丢弃，见 repaint 守卫注记）；
- `tests/fs/test_fs_writefile_void.al` Test 3 的 TODO 解除（「需要长度感知
  字符串 C API」即本修复交付物）：str `"a\0b"` 3 字节断言落地。

## 验证

- 复现守卫直跑转绿：`test_codec_encode_nul.al`（latin-1/utf-8 精确 hex +
  WS 帧头形态）+ 新守卫三件 + `test_fs_writefile_void.al` /
  `test_fileobj_behavior.al` / `test_socket_tcp_bytes.al` 全过；
- 聚焦套件 `--only codec,fs,socket,pty --spec` 四轮全绿：
  100/100、100/100、99/99、28/28（含 SPEC 镜像），零跨轮不一致；
- 全量构建 rc=0（公共头 ABI 变更，VM + 全部 native 模块 + 测试夹具重编）；
  clang-format 23.1.1 全部触碰文件清洁；
- ABI 面论证：`LangSlot` 布局变更按 §20.1 规则③递增版本；树内无预编译
  外部模块（全部源码重编），py/ 不消费 `LangSlot`，无 `sizeof(LangSlot)`
  依赖点；strlen 消费方行为零变化（缓冲区多出的字节被 strlen 隐藏）。
