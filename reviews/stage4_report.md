# ALang 蓝军测试 · 阶段 4 报告：类型系统与语义专项

- **日期**：2026-09-10
- **执行仓库**：`~/repo/alang-tmp/`（与主仓 `~/repo/alang/` 隔离，避免与所有者并行改动冲突；基于同一 HEAD `1c1448a`）
- **范围**：`lang/c/compiler/compiler.cc`（CompileTypeDecl / ValidateTypeAnnotation / InferTypeFromExpr / matches）、`lang/c/vm/`（InstDeclareVar / InstReturnVal / GetSlotTypeFromName / InstBinaryAdd 类型路径）、`type()` 描述符
- **真值标准**：`A_LANG_SPECIFICATION.md`（本次刷新 §3.3.5 / §18.4 / §18.5——阶段 4 全部歧义定案写入 SPEC）
- **基线**：716/710/6 + SPEC 347/347 + benchmark 留档（`--al-only --c-only`，无实现改动）
- **阶段后**：主套件 **738 项，721 过，17 失败**（= 5 个阶段 3 RED 守卫 + 11 个本阶段 RED 守卫 + 1 个既有 readraw RED，逐一对号 issue）；SPEC **349/349**；无回归

## 1. 阶段总结

| 维度 | 数量 |
|---|---|
| 新增 issue（高/中/低） | 8 张（#16–#23）：中 6、中低 1、低 1（无高危——本阶段缺陷均为「静默绕过/失效」而非崩溃） |
| 新增测试 | 25 文件（tests/type_annot/ 23 + SPEC 18_other 2），另补 tests/void/test_void_ordering.al |
| RED 守卫 | 11（#16×1、#17×3、#18×1、#19×2、#21×2、#22×1、#23×1） |
| SPEC 刷新 | §3.3.5 合法类型清单/拼写规则；§18.4 参数化校验范围定案；§18.5 无提升/无重赋值豁免/通配规则 |
| 歧义清零 | 原计划 4 项 spec-ambiguous 全部定案（见 §4），无遗留 |

## 2. 缺陷清单（按风险降序）

| # | 风险 | 标题 | 根因位置 | 守卫（状态） |
|---|---|---|---|---|
| 16 | 中 | `int/float/bool + str` 静默拼接（含 `+=`），违反 §4.2 error 规则（所有者确认按缺陷） | vm.cc:6265 `IsString() \|\| IsString()` 分支对双方 AppendSlotStr | test_str_concat_error（RED，期望 `cannot be added`） |
| 17 | 中 | 注解校验三口子失效：普通重赋值 / 已有变量后缀注解 / fstr 初始化 | compiler.cc:901 仅带注解赋值调 ValidateTypeAnnotation；fstr 推断 Unknown | test_annot_reassign/postfix/fstr_bypass ×3（RED，期望 `type mismatch for variable`） |
| 18 | 中 | `set[T]` 元素校验缺失 | compiler.cc:530-532 Set 分支不收集元素；605-607 消息无参数 | test_set_elem_validation（RED） |
| 19 | 中 | 注解类型名合法性：未知名/类名三层兜底静默 no-op（CompileTypeDecl End / matches else / GetSlotTypeFromName SlotInvalid） | compiler.cc:311-332、399-419、417-419；vm.h:2011-2034 | test_unknown_type_name + test_class_type_annot（RED，期望 `not a supported annotation type`） |
| 20 | 中/低 | `bytes` 后补类型未全流程接入：变量注解路径零校验（`x : bytes = 5` 通过）、推断器无 bytes 字面量映射；返回路径已接线 | compiler.cc:314-332 / 399-419 / 456-473 | **无守卫（所有者指示）**——证据与接线清单在单内 |
| 23 | 中 | `dict[K,V]` 参数不校验（定案：校验；spec-first，可行性评估 ~45 行全在 compiler.cc） | compiler.cc:530-532 无键值推断；429-444 matches 无 Dict 分支 | test_dict_param_validation（RED） |
| 22 | 中 | 混合列表通配推断匹配一切注解（`[1,"a"]` 过 `list[int]`） | compiler.cc:394-396 `kind==Wildcard → true` | test_mixed_list_wildcard（RED） |
| 21 | 低 | 类型名大小写变体两路径行为相反（var 静默放行 / ret 强制校验）；定案：统一拒绝并指引，`string` 别名合法 | vm.h:2011-2034 大写别名；compiler 侧无大写分支 | test_capitalized_var/ret_annot ×2（RED，期望 `is incorrect, use`） |

## 3. 测试用例集合（落盘路径）

- `tests/type_annot/`（23 文件）：RED 守卫 11 + 正向矩阵 12（注解四形态/dup-decl/无提升 pin ×2/参数化矩阵/返回类型 runtime ×3/type() 描述符 + arity）
- `tests/SPEC/18_other/5_type_inference/`：test_no_widening_spec（正向形态；负向为编译错误，SPEC harness 无 .expected 且不可进程内捕获 → 指针指向 type_annot 守卫）+ test_spelling_rules_spec（string 别名正反说明）
- `tests/void/test_void_ordering.al`：§18.2 唯一未覆盖角（void 排序恒 false + type(void).name）

## 4. 定案记录（全部无歧义，SPEC 已同步）

| 项 | 定案 | 载体 |
|---|---|---|
| A 无数值提升 | 合规规则化：注解双向严格（`x : float = 5` 编译错误） | SPEC §18.5 + 2 个 `.expected` pin |
| B 混合通配 | 缺陷 #22：通配推断仅配 `[*]` 注解 | issue + RED 守卫 |
| C dict 参数 | 校验（定案）；可行性「不复杂、可行」评估结论附 issue #23 | spec-first + RED 守卫 |
| D 拼写 | `string` 合法别名（SPEC 写明）；大写变体拒绝 | SPEC §3.3.5 + #21 |
| E 类名注解 | 不支持 → 编译报错；SPEC 写明清单与规则 | SPEC §3.3.5 + #19 守卫 |
| F bytes | 后补未接线 → issue 单 only（无守卫，所有者指示） | #20 |

## 5. 遗留疑问 & 观察

1. **无 spec-ambiguous 遗留**——原 4 项全部定案落 SPEC。
2. 观察项：`void <= 1`/`>= 1` 实测恒 false（与排序规则一致，已随 void_ordering pin）；`type()` 对函数值/协程句柄的形态未在 SPEC 出现，留待阶段 5/6 触达时随测。
3. RED 守卫合计 16（阶段 3 的 5 + 本阶段 11）+ readraw = 17 预期失败，全部与 issue 单一一对应；开发者按单合入后逐个转正，验收流程不变（修复方建 tofix_issue_N.md → 蓝军回归 → _resolved）。

## 6. 下一步

完成判定对齐：类型表 100% 覆盖（注解四形态 × 基础/参数化/void/tensor/拼写规则 × 正反两面）✅；≥12 场景（25 文件）✅；缺陷全立单并汇总 ✅；歧义清零 ✅。

**建议进入阶段 5（作用域、函数、控制流专项）。**
