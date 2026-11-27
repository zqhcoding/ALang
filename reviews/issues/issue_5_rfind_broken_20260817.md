# Issue 5: `str.rFind` 传参错误导致永远返回 -1（连锁破坏 logging / SPEC find / naming / builtin_functions）

- **问题编号**: 5
- **问题分类**: 字符串方法实现 bug（v0.2 Unicode 改动引入的回归）
- **风险等级**: 高（`rFind` 对几乎所有非空前缀/子串返回 -1，连锁破坏依赖它的 logging 模块层级、SPEC find/naming/builtin 等 5 个测试）
- **日期**: 2026-08-17
- **状态**: resolved（2026-08-19 审计方验收通过；HEAD 已含正确实现，见 tofix_issue_5_resolved.md）
- **来源**: 完整测试套件回归观察（用户工作区改动后新增 6 个失败：`logging/test_hierarchy`、`module/test_logging`、SPEC `str_find`/`naming_conventions`/`builtin_functions`，以及 mem_suite `exception_rethrow`，后者是 Issue #2 的守卫）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` 字符串方法：`s.rFind(sub)` 返回 sub 最后出现位置（或 -1）。基于此，`"a.b".rFind(".")` 应返回 1，`"hello world".rFind("o")` 应返回 7。

## 实际实现源码证据

`lang/c/vm/vm.cc:1486`（v0.2 Unicode 改动后的实现）：

```cpp
} else if (method == "rFind") {
    // str.rFind(sub) — v0.2: returns CODEPOINT index of last occurrence.
    ...
    const GcString *needleGs = args[0].GetString();
    size_t pos = strVal.rfind(needleGs->data.data(), 0, needleGs->data.size());
    if (pos == std::string::npos) {
      result = Slot::Int(-1);
    } else {
      result = Slot::Int(static_cast<ssize_t>(ByteToCodepointIndex(strVal, pos)));
    }
```

HEAD 版本（正确）：`strVal.rfind(args[0].GetString()->c_str())` — 单参数，从字符串末尾向前搜索。

根因：C++ `std::string::rfind(const char* s, pos, n)` 的语义是「在 `[0, pos]` 范围内搜索 s 的前 n 个字符」。这里误传 `pos=0, n=needleLen`，搜索范围被限制为字符串开头的 n 个字节，也就是只在 `str[0..needleLen)` 里找。needle 不在字符串开头时（绝大多数输入都如此）返回 `npos`，最终被转成 -1。

验证实验（C++ 独立复现）：

```
s = "hello world"
rfind("o", 0, 1) = npos   （错误，应为 7）
rfind("o")       = 7      （正确）
```

## 连锁影响（同一根因的 5 个测试失败）

| 失败测试 | 失败断言 | 连锁机制 |
|----------|----------|----------|
| `tests/logging/test_hierarchy.al` | `child.parent == parent` | `stdlib/logging.al:549` 用 `name.rFind(".")` 分割父 logger 的名字，返回 -1 之后得到 `parent = getLogger("")`（root），而不是正确的 `getLogger("a")`，因此层级错误 |
| `tests/module/test_logging.al:185` | `child.parent == parent` | 同上 |
| `tests/SPEC/9_string/6_methods/4_find/test_str_find.al` | `s.rFind("o") == 7` 等 4 条 | 直接调用 rFind |
| `tests/SPEC/28_naming/test_naming_conventions.al` | `s.rFind("world") == 6` | 直接调用 rFind |
| `tests/SPEC/18_other/6_builtin_functions/test_builtin_functions.al` | `s.rFind("l") == 3` | 直接调用 rFind |

HEAD（clean stash）下这 5 个测试全部 PASS（exit=0），证实为 v0.2 改动引入。

## 修复方案（附补丁，审计方建议）

保持 v0.2 的「返回 codepoint 索引」意图，但修正搜索参数：

```diff
--- a/lang/c/vm/vm.cc
+++ b/lang/c/vm/vm.cc
@@ } else if (method == "rFind") {
     const GcString *needleGs = args[0].GetString();
-    size_t pos = strVal.rfind(needleGs->data.data(), 0, needleGs->data.size());
+    size_t pos = strVal.rfind(needleGs->data);
```

修复后 `strVal.rfind(needleGs->data)` 用 std::string 重载（2 参），从字符串末尾向前找完整 needle。随后 `ByteToCodepointIndex` 将字节位置转 codepoint 索引，符合 v0.2 意图。

**注意**：C++ `rfind` 的 2 参 C 字符串形式 `rfind(const char* s, size_t pos)` 中第 2 参是 pos（搜索起点），传 needle 长度会错误地限制起点；必须用 string 重载 `rfind(const std::string&)` 或 `rfind(data, std::string::npos, len)`。审计方已用 C++ 独立验证：`rfind(string)` 与 `rfind(c_str, npos, n)` 均返回正确位置 7，`rfind(data, 0, n)` 与 `rfind(data, n)` 均返回 npos。

## 复现测试用例

守卫测试（已含在 SPEC 套件中，无需新增）：
- `tests/SPEC/9_string/6_methods/4_find/test_str_find.al`
- `tests/SPEC/28_naming/test_naming_conventions.al`
- `tests/SPEC/18_other/6_builtin_functions/test_builtin_functions.al`
- `tests/logging/test_hierarchy.al`、`tests/module/test_logging.al`

最小复现（临时文件）：

```al
s = "hello world"
assert(s.rFind("o") == 7)   # 当前 -1，断言失败
s2 = "a.b"
assert(s2.rFind(".") == 1)  # 当前 -1，断言失败
```

## 危害与现象

- `rFind` 方法对所有非空前缀/子串返回 -1，功能完全失效；
- 依赖 `rFind` 的标准库 `logging` 模块层级结构错误（子 logger 全部挂到 root 下）；
- 用户代码中使用 `rFind` 做反向查找时静默得到 -1，无任何报错。

## 备注

- 修复后需重新编译 `output/lib/logging.alc`（stdlib）并回归验证。
- 审计方已按纪律不改 ALang 实现；此 bug 属于开发者 v0.2 Unicode 并行改动，附补丁供合入。