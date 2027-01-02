# issue_593: JSON 解析器拒绝合法文档：嵌套对象之后还有键的沙箱策略解析失败

- **类别**: 标准库 / json（modules/json/cjson-src 的 cJSON 1.7.18 解析器；lang/cli/sandbox.cc 的策略加载）
- **风险**: 高（`json.parse` 对合法文档抛 JSONDecodeError；`--sandbox-os` 对合法策略文件报"not valid JSON"，Linux 聚焦
  套件中 `tests/safety/test_safety_sandbox_pty.al` 因此判负）
- **日期**: 2026-12-30
- **状态**: non-issue 确认。2027-01-02 审计方复核通过：立案前提不成立，发现单列出的基线分支写出的策略字符串本身不配平。
- **原状态记录**: tofix（2026-12-30 开发方核查并修复守卫，待审计方验收；原状态 open，2026-12-30 审计方验收轮发现）

## 现象（macOS arm64 与 Linux x86_64，release 构建，树 8bbf8df53）

```al
import json
doc = '{"version":1,"fs":{"read":["/srv/alang/checkout-tree","/usr","/etc","/proc","/dev","/sys"],' +
       '"write":["/tmp/al_d516f70a6cf427ae"],"net":"none"}'
json.parse(doc)
```

两个平台都抛出：

```
JSONDecodeError: parse: invalid JSON at position 140 (line 1, column 141)
```

位置 140 是文档的最后一个字节（文档长 141 字节）。同一文档在以下改动之一后解析成功：把 `"net":"none"` 移到文档
开头；去掉 `"net":"none"`；把 read 数组的第一个元素换成同样长度的 `/"` + 22 个 `a`。read 数组只有 5 个元素
（去掉 `/sys`，文档长 134 字节）的版本同样失败。

Linux 构建主机上 `al --sandbox-os=<策略文件> --code "print(1)"` 对 141 字节的策略连续 30 次报
`sandbox policy: not valid JSON (})`，对 66 字节与 73 字节的策略连续 30 次都正常进入沙箱初始化。
`tests/safety/test_safety_sandbox_pty.al` 的 Landlock 探测策略正是这种形状，探测输出不含"Landlock is
unavailable"，守卫被判定为沙箱可用并继续执行，在第一段断言处失败：

```
AssertionError: a sandboxed terminal program must enter raw mode and draw a frame:
al: sandbox-os: sandbox policy: not valid JSON (})
```

## 根因

解析器本身。用仓库内的 `modules/json/cjson-src/cJSON.c` 编译一个二十行的独立程序，只调用
`cJSON_ParseWithLengthOpts(text, len, &end, 0)`、`cJSON_ParseWithOpts` 与 `cJSON_ParseWithLength`，对该文档三个
入口都返回空指针；`cJSON_GetErrorPtr()` 指向最后一个 `}`。同一程序对换序后的文档解析成功。把缓冲区换成末尾补零
的副本、把长度加一并要求 NUL 结尾，结果不变，排除了越界读取。失败随文档内容变化而与长度无关，属于 1.7.18 解析路径
中的逻辑错误。`lang/cli/sandbox.cc:365` 自 `c27ee8b3b` 起改为直接编译该解析器，因此策略加载与 `json.parse`
同时受影响。

## 影响

嵌套对象之后还有键的合法 JSON 文档可能被拒绝。沙箱策略、结构化事件解析（宿主侧以 cJSON 读取）与普通 `json.parse`
调用都面对同一解析器。

## 复现测试用例

`tests/json/test_json_parse_nested_policy_document.al`（当前状态：预期失败，rc=1）。

## 复现命令

```
cd <checkout>
output/bin/al tests/json/test_json_parse_nested_policy_document.al
# Linux 构建主机：
output/bin/al tests/safety/test_safety_sandbox_pty.al
```

## 修复方向

不修改 vendored 代码的前提下，可行的路线是把 `modules/json/cjson-src` 整体回退到解析该文档正确的上一版本
（1.7.17），并以本守卫与既有 json 守卫为回归面。项目代码无法绕开：三个解析入口对本文档都失败。修复后在 Linux 构建
主机上重跑 `tests/safety` 类目。

## 验收标准

1. 守卫在三个平台上通过。
2. `tests/json`、`tests/safety`、`tests/cli` 聚焦套件在三个平台上通过。
3. Linux 构建主机上 `tests/safety/test_safety_sandbox_pty.al` 按主机是否启用 Landlock 输出 PASS 或带原因的 SKIP。

## 开发方核查记录（2026-12-30）

本单的立案前提不成立，详见 `reviews/issues/tofix_issue_593_resolved.md`。发现单与守卫中的文档有两个 `{`、一个 `}`，不是合法
JSON，解析器拒绝它是正确行为；发现单列出的三种"解析成功"改动都恰好把括号补成了两个。真实的缺陷是
`tests/safety/test_safety_sandbox_pty.al` 的 Linux 分支写出的策略缺少闭合 `"fs"` 对象的 `}`，已修正。
`tests/json/test_json_parse_nested_policy_document.al` 原先断言畸形文档必须解析成功，与 SPEC §16 相反，已按 SPEC 更正为
两个方向：配平的策略文档必须解析，畸形文档必须抛 `JSONDecodeError`。风险等级由"高"更正为守卫缺陷，解析器与策略加载器
没有改动。
