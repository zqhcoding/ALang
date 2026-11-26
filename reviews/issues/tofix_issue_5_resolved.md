# Issue 5: `str.rfind` 传参错误（v0.2 Unicode 改动引入的回归），状态 tofix

- **问题编号**: 5
- **分类**: 字符串方法实现 bug（v0.2 Unicode 改动引入的回归）
- **修复状态**: tofix（经验证 HEAD 已含正确实现；等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18

## 复现情况（修复前验证）

> 说明：验证修复时发现，当前 HEAD（`64cb0be2` 引入 v0.2 Unicode 重构，`4fbc0b21`、
> `bc94f6aa`、`61548318` 为后随修复）中 `str.rfind` 的实现已经是正确形式
> （`pos = strVal.size()`，不是问题单所引用的 `0`）。因此不需要再另行合入新的改动；
> 本次做的是：核验根因描述、对照问题单的建议、回归验证全部受影响的测试。

## 根因（引用问题单，已验证一致）

C++ 的 `std::string::rfind(const char* s, pos, n)` 的语义是在 `[0, pos]` 范围内搜索 s 的前 n 个字节。
问题单引用的错误写法 `rfind(needleGs->data.data(), 0, needleGs->data.size())` 把搜索范围
限制在字符串开头的 n 个字节，所以大多数输入返回 `npos`，结果就是 `-1`。

HEAD 当前实现（`lang/c/vm/vm.cc`，`rfind` 分支）：

```cpp
size_t pos = strVal.rfind(needleGs->data.data(), strVal.size(), needleGs->data.size());
if (pos == std::string::npos) {
  result = Slot::Int(-1);
} else {
  result = Slot::Int(static_cast<ssize_t>(ByteToCodepointIndex(strVal, pos)));
}
```

即 `pos = strVal.size()` 使搜索覆盖整个字符串，符合问题单修复方案的意图
（`strVal.rfind(needleGs->data)` 等价，且保留「返回 codepoint 索引」的 v0.2 语义）。

## 验证记录

| 测试 | 结果 |
|------|------|
| `tests/SPEC/9_string/6_methods/4_find/test_str_find.al`（`s.rfind("o")==7`, `"l"==9`, `"hello"==0`, `"xyz"==-1`） | PASS |
| `tests/SPEC/28_naming/test_naming_conventions.al`（`s.rfind("world")==6`） | PASS |
| `tests/SPEC/18_other/6_builtin_functions/test_builtin_functions.al`（`s.rfind("l")==3`） | PASS |
| `tests/logging/test_hierarchy.al`（`name.rFind(".")` 分割父 logger） | PASS（`[a.b.c]` 层级正确） |
| `tests/module/test_logging.al`（同上） | PASS |
| 最小复现 `"hello world".rfind("o")==7`、`"a.b".rfind(".")==1` | PASS |
| Unicode codepoint：`"héllo wörld".rfind("ö")==7`、`rfind("hé")==0`、`rfind("xyz")==-1` | PASS |

## 待报告者验收

- 请运行上述 5 个受影响测试，确认它们已经转为通过（问题单表格里这 5 项是失败的）；
- 请自行按问题单最小复现验证 `assert(s2.rFind(".") == 1)`（注意方法名现为全小写 `rfind`，
  大写 `rFind` 会得到明确指引报错 `'rFind' is incorrect, use 'rfind'`）；
- 请运行完整测试套件回归，确认无新增失败。

## 报告者验收（2026-08-19）

- ✅ `tests/SPEC/9_string/6_methods/4_find/test_str_find.al` PASS（exit=0，`PASS: §9.6.4 find`）
- ✅ `tests/SPEC/28_naming/test_naming_conventions.al`、`tests/SPEC/18_other/6_builtin_functions/test_builtin_functions.al` PASS
- ✅ `tests/logging/test_hierarchy.al`、`tests/module/test_logging.al`、SPEC `12_module/4_stdlib/1_logging/test_logging.al` PASS
- ✅ 最小复现 `"hello world".rfind("o")==7`、`"a.b".rfind(".")==1` 验证通过
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46
- ✅ 状态更新：open → resolved（备注：v0.2 已统一方法名为小写 `rfind`，大写 `rFind` 得到指引报错）