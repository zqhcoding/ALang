# tofix Issue #16: 混合 str 算术抛出指引性 TypeError（§4.2 严格规则落地）

- **红方修复**：2026-09-11
- **对应 issue**：`issue_16_str_concat_silent_20260909.md`（中，§4.2 类型强制规则违反）
- **状态**：tofix（待蓝军验收）

## 根因

SPEC §4.2 明文规定 `str | int/float/bool → error（不自动拼接）`，但二进制加法的**全部四条执行路径**在任一操作数为字符串时静默拼接（`1 + "s"` 得 `"1s"`，exit 0）：

1. `InstBinaryAdd` 主路径（lang/c/vm/vm.cc:6267）——`lhs.IsString() || rhs.IsString()` 分支对双方 AppendSlotStr
2. `RunCoroSlice` 内联热路径副本（vm.cc:15034）——同一逻辑的展开拷贝
3. `InstBinaryAddConst` 融合指令（local + 编译期常量，vm.cc:16026）——`cons.type == ConstType_str` 分支
4. `IncLocal` 融合自增（`x += "s"`，vm.cc:16599）——`+=` 复用同一拼接逻辑

`+=` 经 CompileAugAssign 复用 InstBinaryAdd/IncLocal，同样中招。BINARY_OP 宏（Sub/Mul/Div）对字符串已正确报错（`only '+' is supported for string operation`），无需改动。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/vm/vm.cc` | ①主路径 `||` → `&&`（仅 str+str 拼接）②热路径副本同步 ③InstBinaryAddConst 拆分：双方字符串走拼接，混合抛 TypeError ④IncLocal 混合抛 TypeError。新错误消息：`'str' and 'int' cannot be added; use str(x) for explicit conversion`（按操作数实际类型名填充，GetSlotTypeStr） |

**行为变化**：`1 + "s"`、`"s" + true`、`x += 1`（x 为 str）等全部从静默拼接变为 TypeError。str+str、list+list、int/double 提升等合法路径不变。

**生态迁移（本次提交一并完成）**：stdlib 与测试中依赖隐式拼接的调用点迁移至 `str(x)` 显式转换或 f-string——stdlib/logging.al 9 处、SPEC §9.2.6 测试按所有者裁决重写（断言 TypeError + 显式转换/f-string 正例）、tests/string、tests/exception（throw 载荷）、tests/re、tests/math、tests/fs、tests/pty、tests/os、tests/time、tests/dict、tests/set、tests/array、tests/basic、tests/debug、tests/builtin、tests/logging、tests/integration、12_module cli_args 共 ~30 文件。

**规则沉淀**：AGENTS.md Code Style 与 reviews/plan.md §3.3 新增「代码注释与提交信息自包含」纪律（本修复同时清理了全部相关表述）。

## 验证记录（macOS arm64 / Apple M4，2026-09-11）

1. **守卫转正**：`tests/type_annot/test_str_concat_error.al` → exit 1 + `'int' and 'str' cannot be added; use str(x) for explicit conversion`，匹配 .expected。
2. **四路径逐一验证**：int+str / str+int / `x += "s"` / `x += 1`（x 为 str）/ local+const 混合 → 全部 exit 1 + 指引消息。
3. **合法路径不回归**：str+str、list+list、int+int、int+float、`+=` 同型拼接全部保持。
4. **全量套件**：757 项 / 740 过 / 17 失败（= 10 个其余 type_annot RED 守卫 + 6 个 io stdin 遗留 + 1）——与修复前台账一致（本守卫从失败清单消失）。SPEC 349/349。
