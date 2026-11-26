# Issue #243 — [compiler/作用域] 模块级 for-in 元素与 import 同名时遮蔽不恢复

- **类目**：compiler / 作用域
- **风险**：中（模块顶层执行过 `for path : arr` 之后，同名的模块命名空间再也取不回来）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：单独运行 test_forin_module_shadow_restore.al 通过，全量套件连跑两轮通过；状态行在 2026-11-16 审计时与本单实际状态对齐）

## 现象（实测）

```al
import path
xs = [1]
for path : xs { }
<: path                  # 1（int，非模块命名空间）
path.toSlash("a/b")      # TypeError: expected object or string slot for CallMethod, got: int
```

SPEC §5.2.2 写的是"模块级 import 的循环结束后重新解析回模块命名空间"，
实测在模块顶层并不会恢复（SPEC 已同步改成"已知限制"）。
函数作用域内对模块级 import 的遮蔽同样不会恢复（这一例外 SPEC 原本就有记录）。

## 根因方向

`lang/c/compiler/stmt_control.cc`：循环结束时清除元素符号的逻辑
（`:637-642`，`elemShadowsModuleNamespace` 分支）只在 `elemSymbolIsNew`
（`:255,301`）为真时才执行。模块顶层的循环元素复用了 import 已经占用的符号槽位，
此时 `elemSymbolIsNew == false`，清除逻辑不执行，循环元素写入的就是 import 的槽位。

## 修复方向

模块级 for-in 元素名与 `importedNamespaceToModule_` 里的 import 冲突时，改用遮蔽用的
临时槽位，或者在循环结束时无条件恢复 import 绑定。恢复之后，SPEC §5.2.2 里"重新解析回
模块命名空间"的表述可以还原。
