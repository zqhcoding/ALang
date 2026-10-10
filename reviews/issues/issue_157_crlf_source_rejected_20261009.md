# Issue #157 — [lexer/中] CRLF 源文件无法解析（`\r` 未剥除，Windows 生态兼容缺口）

- **分类**: 词法跨平台健壮性（行尾序列处理 × §17.5 行尾策略）
- **风险**: **中**（Windows 工具链产出/编辑过的 `.al` 文件一律拒收；同仓库此前已处理过
  UTF-8 BOM 同族问题（issue #10），CRLF 是 Windows 默认行尾，命中面更广）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×2 轮 + 文件路径探针：CRLF 解析正常、孤立  报 \x0d）；SPEC §17.5 同步）

## 现象

```bash
$ printf 'print("hello")\r\nprint("world")\r\n' > /tmp/crlf.al
$ output/bin/al /tmp/crlf.al
/private/tmp/crlf.al:1:15: unrecognized character ''
# rc=1，两个 print 均未执行
```

`\r` 落进词法器后未被任何分支匹配，报 `unrecognized character ''`（消息里字符
显示为空——`\r` 不可见，误导排查）。

## 根因方向

源文件读取路径（lexer 输入预处理）按 `\n` 分行/剥行尾，但未剥 `\r\n` 中的 `\r`。
对照既有先例：stdin/fs.readFile 均剥 BOM 而（修复前的）源文件不剥被定性为缺陷
（issue #10）；`\r` 是同一层（源输入规范化）的姊妹缺口。SPEC §17.5 记载了行尾
与语句分割策略，但未豁免对 CRLF 的拒收。修复：词法器把紧邻 `\n` 前的 `\r`
静默剥除（POSIX LF 与 Windows CRLF 统一为 LF 语义），孤立 `\r`（老 Mac 形态）
可按不可见空白跳过或同样报错——SPEC 决策。

## 期望

CRLF 文件与 LF 文件行为完全一致；错误消息（若保留对孤立 `\r` 的拒收）需显示
转义形态如 `'\r' (0x0D)` 而非空字符串。

## 复现测试用例

`tests/fuzz/test_crlf_source_eval_parse.al`（GREEN 守卫：CRLF 字节内嵌于字符串经
`eval()` 进入词法器——夹具不受 git EOL 转换影响；`.expected` 钉「CRLF 与 LF 行为
一致 + exit 0」，`--only fuzz` PASS）。

## 复现

```bash
printf 'print("hello")\r\nprint("world")\r\n' > /tmp/crlf.al && output/bin/al /tmp/crlf.al
# 修复后：helloworld，rc=0 —— 与 LF 行为完全一致

printf 'print("lone")\r print("cr-mid")\n' > /tmp/crmid.al && output/bin/al /tmp/crmid.al
# 修复后：unrecognized character '\x0d'，rc=1 —— 孤立 \r 仍拒绝，消息可见
```

## 修复

两处（lang/c/lexer/lexer.cc）：

1. `ReadLine`（getline 之后、BOM 剥除之前）剥除行尾 `\r`——文件流与字符串流
   （eval 路径）统一，CRLF 与 LF 解析一致（lexer.cc:450-460）；
2. `TokenInLine` 的不可识别字符分支补控制字符形态：`badByte < 0x20 || == 0x7F`
   时报 `unrecognized character '\x0d'` 转义形态，不再显示不可见空字符
   （lexer.cc:412-417）。

行中间孤立的 `\r`（非行尾）保持拒绝。SPEC §17.5 增补「行尾统一为 LF 语义」条目。

## 验证

- CRLF 文件（平坦语句 + 缩进块）与 eval 内嵌 CRLF 均正常执行 rc=0；
- 孤立 `\r` 仍拒绝，消息显示 `'\x0d'` 可检索；
- 守卫 `fuzz/test_crlf_source_eval_parse.al` 双轮 PASS（自 `test_crlf_source_eval_reject`
  改名，守卫形态从 RED 转 GREEN）；
- `--only fuzz,lexer,parser,error,basic` 161×2 全绿（3 个 FAIL 为 #158-#160 的
  RED 守卫，属未修复记账）。

## 下游影响

Windows 上任何编辑器（VS/VS Code 默认 CRLF、记事本）保存的 ALang 源文件直接不可用，
错误信息不含可见字符无从自诊；git autocrlf 检出形态同样触发。下游 FreeAccess 在
Windows 侧曾因 BOM 同族问题受阻（issue #10），CRLF 命中面更广。
