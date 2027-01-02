# tofix_issue_593 — JSON 解析器拒绝策略文档：立案前提更正，沙箱守卫写出的策略不配平（#593）

- **状态**: non-issue 确认。2027-01-02 审计方复核通过：立案前提不成立，发现单列出的基线分支写出的策略字符串本身不配平。
- **原状态记录**: tofix（2026-12-30 开发方核查完成并修复守卫，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_593_json_parser_rejects_valid_nested_document_20261230.md`

## 核查结论

解析器没有缺陷。发现单引用的 141 字节文档不是合法 JSON：它有两个 `{`、一个 `}`。`"net"` 写在 `"fs"` 对象内部，
`"fs"` 对象没有闭合，外层对象也没有闭合。解析器在最后一个字节报错，正是期望读到第二个 `}` 的位置。

用仓库内 `modules/json/cjson-src/cJSON.c` 编译独立程序，对下列文档计数括号并调用 `cJSON_ParseWithLengthOpts`：

| 文档 | `{` | `}` | 结果 |
|---|---|---|---|
| 发现单的 141 字节文档 | 2 | 1 | 解析失败，错误位置 140 |
| 去掉 `/sys` 的 134 字节文档 | 2 | 1 | 解析失败，错误位置 133 |
| `"net"` 移到开头的文档 | 2 | 2 | 解析成功 |
| `"fs"` 闭合后 `"net"` 在顶层的 143 字节文档 | 2 | 2 | 解析成功，解析结束位置等于长度 |

发现单列为"解析成功"的三种改动都恰好把括号补成了两个。解析器的行为与 JSON 文法一致。

## 根因

`tests/safety/test_safety_sandbox_pty.al` 的 `PolicyPath` 在 Linux 分支把策略写成
`{"version":1,"fs":{"read":[...],"write":[...],"net":"none"}`，`"write"` 数组之后直接接 `"net"`，缺少闭合 `"fs"`
对象的 `}`。同一函数的 macOS 分支与 Windows 分支写的是 `"],"write":[...]},`，括号配平。Linux 构建主机上探测策略因此
被策略加载器以 `not valid JSON (})` 拒绝，探测输出不含 "Landlock is unavailable"，守卫被判定为沙箱可用并进入断言段。

`tests/safety/test_safety_sandbox_unix.al` 的三个分支写出的策略都配平，没有改动。

## 修复内容

- `tests/safety/test_safety_sandbox_pty.al` 的 Linux 分支在 `"write"` 数组之后补上闭合 `"fs"` 对象的 `}`。
- `tests/json/test_json_parse_nested_policy_document.al` 原守卫断言上述畸形文档必须解析成功，与 SPEC 的 `json.parse`
  契约相反（SPEC §16 的 `json.parse` 异常表：无法解析的文本抛 `JSONDecodeError`）。按 SPEC 更正：括号配平、`"fs"` 闭合后 `"net"` 在顶层的策略
  文档必须解析且各字段往返一致；发现单的畸形文档必须抛 `JSONDecodeError`，错误位置是最后一个字节。

没有改动 vendored 的 cJSON，也没有回退其版本。

## 守卫

- `tests/json/test_json_parse_nested_policy_document.al`（已按 SPEC 更正，见上）。
- `tests/safety/test_safety_sandbox_pty.al`（Linux 分支的策略写法修正）。

## 验证记录（macOS arm64，release 构建，2026-12-30）

- `tests/json/test_json_parse_nested_policy_document.al` 直跑通过。
- `tests/safety/test_safety_sandbox_pty.al` 在本机越过策略加载，停在 `sandbox initialization failed: Operation not
  permitted`。这是本会话工具沙箱内不能嵌套初始化 macOS 沙箱的环境限制，与策略加载无关。
- 两个沙箱守卫的六个策略分支按同一转义规则求值，均为两个 `{`、两个 `}`。
- Linux 构建主机上的 `tests/safety` 类目结果见审计方验收时的复验。

## 审计方验收记录（2027-01-02）

立案前提不成立。Linux x86_64 构建主机上，`tests/safety/test_safety_sandbox_pty.al` 在 #593 立案时的基线分支写出的策略文档是
`{"version":1,"fs":{...,"net":"none"}`，两个左花括号对一个右花括号；JSON 解析器拒绝这份文档是正确行为。开发方已把守卫改为写出
配平的策略，`tests/json/test_json_parse_nested_policy_document.al` 在三平台套件运行的每一轮通过。本单处置为 non-issue，不要求
解析器接受不配平的文档。
