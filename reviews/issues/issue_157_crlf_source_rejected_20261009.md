# Issue #157: [lexer/中] CRLF 源文件无法解析（`\r` 未剥除，Windows 生态兼容缺口）

- 分类: 词法的跨平台健壮性，行尾序列处理，对应 §17.5 行尾策略
- 风险: 中。Windows 工具链产出或编辑过的 `.al` 文件一律拒收。同仓库此前处理过
  UTF-8 BOM 的同类问题（issue #10）；CRLF 是 Windows 的默认行尾，受影响范围更广。
- 日期: 2026-10-09
- 状态: resolved。2026-10-10 审计方验收通过：守卫回归 2 轮，文件路径探针显示 CRLF 解析正常，孤立 CR 报 \x0d；SPEC §17.5 同步。

## 现象

```bash
$ printf 'print("hello")\r\nprint("world")\r\n' > /tmp/crlf.al
$ output/bin/al /tmp/crlf.al
/private/tmp/crlf.al:1:15: unrecognized character ''
# rc=1，两个 print 均未执行
```

源文件里的 `\r` 进入词法器后没有任何分支能匹配它，于是报 `unrecognized character ''`。
消息里的字符显示为空，因为 `\r` 不可见，容易误导排查。

## 根因方向

源文件读取路径（lexer 输入预处理）按 `\n` 分行并剥掉行尾，但没有剥掉 `\r\n` 中的 `\r`。
对照既有先例：stdin 和 fs.readFile 都会剥 BOM，修复前的源文件路径不剥，那被定性为缺陷
（issue #10）；`\r` 是同一层（源输入规范化）上的同类缺口。SPEC §17.5 记载了行尾
与语句分割策略，但没有说明可以拒收 CRLF。修复方向：词法器静默剥除紧邻 `\n` 之前的
`\r`，让 POSIX LF 与 Windows CRLF 统一为 LF 语义；孤立 `\r`（老式 Mac 行尾）是按
不可见空白跳过还是同样报错，留给 SPEC 决策。

## 期望

CRLF 文件与 LF 文件行为完全一致；如果保留对孤立 `\r` 的拒收，错误消息需要显示
转义形态如 `'\r' (0x0D)`，而不是空字符串。

## 复现测试用例

`tests/fuzz/test_crlf_source_eval_parse.al`（GREEN 守卫：把 CRLF 字节内嵌在字符串里，经
`eval()` 进入词法器，这样夹具不受 git 的 EOL 转换影响。`.expected` 期望「CRLF 与 LF 行为
一致 + exit 0」，`--only fuzz` 通过）。

## 复现

```bash
printf 'print("hello")\r\nprint("world")\r\n' > /tmp/crlf.al && output/bin/al /tmp/crlf.al
# 修复后：helloworld，rc=0 —— 与 LF 行为完全一致

printf 'print("lone")\r print("cr-mid")\n' > /tmp/crmid.al && output/bin/al /tmp/crmid.al
# 修复后：unrecognized character '\x0d'，rc=1 —— 孤立 \r 仍拒绝，消息可见
```

## 修复

修复有两处，都在 lang/c/lexer/lexer.cc：

1. `ReadLine` 在 getline 之后、BOM 剥除之前剥除行尾的 `\r`。文件流与字符串流
   （eval 路径）走同一处理，CRLF 与 LF 的解析结果一致（lexer.cc:450-460）；
2. `TokenInLine` 的不可识别字符分支补上控制字符的显示形态：当 `badByte < 0x20 || == 0x7F`
   时报 `unrecognized character '\x0d'` 这样的转义形态，不再显示不可见的空字符
   （lexer.cc:412-417）。

行中间孤立的 `\r`（不在行尾）仍然拒绝。SPEC §17.5 增补了「行尾统一为 LF 语义」条目。

## 验证

- CRLF 文件（平坦语句加缩进块）与 eval 内嵌 CRLF 都能正常执行，rc=0；
- 孤立 `\r` 仍然拒绝，消息里显示 `'\x0d'`，可以被检索到；
- 守卫 `fuzz/test_crlf_source_eval_parse.al` 连续两轮 PASS。它由 `test_crlf_source_eval_reject`
  改名而来，守卫形态从 RED 转为 GREEN；
- `--only fuzz,lexer,parser,error,basic` 161×2 全绿。其中 3 个 FAIL 属于 #158-#160 的
  RED 守卫，这些缺陷尚未修复。

## 下游影响

Windows 上任何编辑器（VS/VS Code 默认用 CRLF，还有记事本）保存的 ALang 源文件都直接不可用，
而错误信息里没有可见字符，用户无从自行诊断；git autocrlf 检出的文件同样会触发。下游
FreeAccess 在 Windows 上曾因 BOM 的同类问题受阻（issue #10），而 CRLF 是默认行尾，
受影响范围比 BOM 更广。
