# Issue #12: NUL 字节在字符串常量路径被截断 + 字符串比较按 C 语义截断

- **分类**：词法/常量池数据损坏 + VM 比较语义
- **风险等级**：中（静默数据损坏 + 相等性误判）
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 审计方验收通过，见 tofix_issue_12_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项，转义字符测试）

## 现象

字符串字面量中的 `\x00`（词法层已支持 `\xNN` 转义，lexer.cc:657-703 正确产出 NUL 字节）在进入 VM 常量后**连同其后的所有字节一起丢失**；且运行期含 NUL 的字符串（如 `chr(0)`）参与 `==` 比较时按 C 字符串语义截断：

```
"\x00".len        → 0    （期望 1）
"a\x00b".len      → 1    （期望 3，实际得到 "a"）
"a\x00b" == "a"   → true （静默数据损坏）
c = chr(0); c.len → 1    （chr() 正常，见既有 tests/basic/test_chr_nul_byte.al）
c == ""           → true （期望 false！）
```

## 复现测试用例

- `tests/lexer/test_nul_byte_string.al` — **当前预期失败（RED 守卫）**，6 条断言覆盖上述全部形态；修复后转正（exit 0 输出 `NUL byte string PASS`）。

## SPEC 引用

- §16.1.4 转义序列表 + §9 字符串（字符串为字节透明容器；U+0000 合法）
- `tests/basic/test_chr_nul_byte.al` 已确立先例：「chr(0) must produce a 1-byte NUL string, not an empty string」——本 issue 是同一语义要求在**字面量常量路径**与**比较运算路径**上的补全。

## 源码证据（双根因）

### 根因 A：字面量常量路径 strlen 截断

1. `lang/c/compiler/compiler.h:112-119` — `Constant` 结构体的 `value.str` 为裸 `const char*`，**无长度字段**（仅 bytes 有 `strLen`）；编译期 `InternString`（compiler.h:505-509）虽把含 NUL 的 std::string 存入 `stringPool`，但常量只保留了指针。
2. `lang/c/vm/gc.h:725-729` — `GcStringPool::Intern(const char *str)` 以 `std::string(str)` 构造，**该构造函数在首个 NUL 处截断** → `InstLoadConst`（vm.cc:1332-1336，`ConvertConstType` vm.cc:1334 同路径）拿到 `""`/`"a"`。

### 根因 B：比较运算 string_viewstrlen 截断

3. `lang/c/vm/vm.cc:1699-1701` — `CompareSlots` 字符串分支以 `std::string_view l(lhs.GetString()->c_str())` 构造视图：`string_view(const char*)` 按strlen 计长 → `chr(0) == ""` 为 true；`!=`/`<`/`>` 等序比较同样截断。
   - 对比：dict/set 内部用的 `SlotEqual`（vm.h:1181-1191）用 `a->data == b->data`（std::string 完整比较，NUL 安全）——同一语义两条路径不一致。

### 同族受影响点（建议一并修复）

- `vm.cc:2444/2485/2522/2560` — list `contains`/`indexOf` 族用 `strcmp` 判等；
- `vm.cc:2604/2649/2673` — list `sort`/`min`/`max` 用 `strcmp` 排序。
  含 NUL 字符串在这些操作下同样截断。

## 危害

- 源码级：任何含 NUL 的字面量**静默丢字节**，程序语义悄然改变且无任何告警。
- 运行期：`chr(0)` 是文档化行为（TUI/NUL 哨兵场景，见 test_chr_nul_byte.al 注释），此类字符串参与比较/容器操作结果错误。

## 修复方案建议（供开发者合入）

1. 根因 A：为 `Constant` 增加 str/fstr 的长度字段（复用/泛化 bytes 的 `strLen`），或让常量直接持 `GcString*`；`Intern` 增加 `(const char*, size_t)` 重载，`InstLoadConst`/`ConvertConstType` 按长度构造。
2. 根因 B：`CompareSlots` 字符串分支改用 `GcString::data`（std::string，与 `SlotEqual` 一致）；`strcmp` 族调用点（contains/indexOf/sort/min/max）同步替换。
3. 验收标准：`tests/lexer/test_nul_byte_string.al` 转正；`tests/basic/test_chr_nul_byte.al` 及全套件无回归；ASan 无新错误。

## 关联

- 阶段 3 计划测试目标「转义字符」「字符串边界」
- 既有修复先例：`tests/basic/test_chr_nul_byte.al`（chr() 侧同类问题）
