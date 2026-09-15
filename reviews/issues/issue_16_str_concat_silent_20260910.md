# Issue #16: `int/float/bool + str` 静默拼接，违反 SPEC §4.2 强制规则（应报 error）

- **分类**：运算符类型强制（§4.2 混合算术类型强制规则违反）
- **风险等级**：中（静默隐式转换，程序以错误类型继续运行）
- **日期**：2026-09-10
- **状态**：resolved（2026-09-11 蓝军验收通过，见 tofix_issue_16_resolved.md）
- **发现阶段**：阶段 4（类型系统与语义专项）

## 现象

SPEC §4.2 类型强制表明文规定：

> | str | int/float/bool | **error** | 不自动拼接，需用 `str(x)` 或 `fstr()` 显式转换 |
> | int/float | str | **error** | 同上 |

实测实现却对任意一侧为 str 的 `+` 静默拼接（exit 0）：

```
1 + "s"      → "1s"
"s" + 1      → "s1"
"s" + 1.5    → "s1.5"
1.5 + "s"    → "1.5s"
"s" + true   → "strue"
x : int = 1
x += "s"     → x == "1s"（AugAssign 路径同样中招，且静默改写了注解变量的类型）
```

## 复现测试用例

- `tests/type_annot/test_str_concat_error.al`（+`.expected`）— **当前预期失败（RED 守卫）**：期望 `EXIT_CODE=1` + 错误信息含 `cannot be added`；当前 exit 0 静默拼接。

## SPEC 引用

- §4.2「类型强制规则」表（str|int/float/bool → error；int/float|str → error）
- §4.2「特殊行为」：「字符串拼接仅支持 `+` 运算符」语境为 **str + str**

## 源码证据

- `lang/c/vm/vm.cc:6265` — `InstBinaryAdd` 的 `} else if (lhs.IsString() || rhs.IsString()) {` 分支：只要任一操作数是字符串就对**双方**调用 `AppendSlotStr`（int/float/bool 被转成字符串形式拼接）。该分支之前已正确处理 int/int、int/float、float/float、list+list；之后 else 分支已有正确形态的 TypeError（`only support int, float or string binary operation[+]`）。
- `+=` 路径：`CompileAugAssign` 复用同一 InstBinaryAdd，因此 `x += "s"` 同样静默拼接。

## 危害

- 典型笔误 `total + " items"` 之类静默产出字符串，下游类型错误被推迟甚至无法暴露；
- 与 §4.2 设计意图（强制显式转换）直接相悖，削弱整套类型系统的可信度。

## 修复方案建议（供开发者合入）

1. `vm.cc:6265` 条件由 `||` 收紧为 `&&`：仅 str+str 拼接；混合情形落入现有 else 分支抛 TypeError。
2. 错误消息建议带指引（与项目消息质量惯例一致）：`'str' and 'int' cannot be added; use str(x) for explicit conversion`（按实际操作数类型名填充）。
3. 注意与 list+list、str*int（未定义）等相邻分支的边界回归。
4. 验收标准：守卫转正；`tests/SPEC/4_operators/`、`tests/operators/`、`tests/string/` 相关拼接用例无回归（str+str 仍拼、list+list 仍拼）。

## 关联

- 阶段 4 计划测试目标「类型强制表」；§4.2 为阶段 4 SPEC 依据之一
- `string_alias` 等类型拼写问题另见 #21
