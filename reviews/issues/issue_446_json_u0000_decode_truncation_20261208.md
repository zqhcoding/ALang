# 446 — json `\u0000` 转义解码在嵌入 NUL 处截断（cJSON valuestring 无长度域）

分类为原生模块数据保真（NUL 家族）。风险为中。2026-12-08 登记，状态为 resolved（2026-12-10，提交 `b72e22ca5`）。

## 观测行为（实测）

`json.parse('"a\\u0000b"')` 解码结果长度为 1（内容 `"a"`），`\u0000` 之后的载荷静默丢失：

```text
u0000-decode len=1
```

同家族的另外两个方向已在 2026-12-08 修复落库（json_adapter.cc 长度感知改造）：

1. stringify 输出：`"a"+NUL+"b"` 现在编码为 `["a\u0000b"]`（此前 strlen 截断为 `["a"]`，
   静默丢数据）。
2. parse 输入：字符串字面量内的原始 NUL 字节现在按既有控制字节契约拒绝
   （`parse: raw control byte inside a string`），此前 strlen 截断让 `["a<NUL>b"]`
   静默解码为 `["a"]`。

## 根因

cJSON 的 `valuestring` 是 NUL 结尾 C 串，无长度域；`\u0000` 转义由
`utf16_literal_to_utf8` 写入嵌入 0x00 字节后，`MkStr`（json_adapter.cc:17）只能按
`strlen` 重建字符串，嵌入 NUL 之后的字节全部丢弃。`modules/json/cjson-src/` 为
vendor 只读代码（AGENTS.md 第三方约束），无法在 cJSON 侧补长度。

## 影响面

含 `\u0000` 转义的 JSON 文档经 json.parse 解码后静默截断（二进制协议载荷、文本
分段标记场景）。与 #405 修复前 re 模块的 NUL 截断同族；stringify→parse 的 NUL
往返在此修复后仍不保真（编码侧转义、解码侧截断）。

## 根因方向

1. 解码侧绕过 cJSON 的字符串长度盲区：parse 前预扫描原文记录 `\u0000` 的出现位置，
   解码后按记录重写受影响字符串槽（文本级映射，无需动 vendor）。
2. 或对字符串节点改用带长度的自定义解码路径替换 `valuestring` 读取（仍只经
   cJSON 公共 API 拿 token 边界）。
3. 契约方向：`\u0000` 转义解码应产出长度承载的嵌入 NUL（与 VM 字符串槽契约一致），
   stringify→parse 全保真；修复后补守卫 `tests/json/test_json_nul_roundtrip.al`
   （当前轮守卫只钉住已修复的输入/输出两侧，解码侧断言随本修复恢复）。

## 复现命令

```bash
cd <checkout>
printf 'import json\n<: str(json.parse(\x27"a\\u0000b"\x27).len)\n' > /tmp/repro_json_u0000.al
output/bin/al /tmp/repro_json_u0000.al   # 现状 1，修复后 3（随后删除临时文件）
```

## 修复与验证

解析前在项目层把字符串中的 `\\u0000` 转义替换为未冲突的私有区码点，cJSON
完成语法解析后再将该码点恢复为嵌入 NUL，并按长度创建 ALang 字符串。对象键使用同一
恢复路径。vendor cJSON 保持不变。

`tests/json/test_json_nul_roundtrip.al` 验证了转义解析、嵌入 NUL 的长度和字节位置，
以及 stringify→parse 往返。JSON 聚焦套件通过，守卫输出为
`test_json_nul_roundtrip: PASS`。
