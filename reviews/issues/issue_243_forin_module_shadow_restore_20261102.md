# Issue #243 — [compiler/作用域] 模块级 for-in 元素与 import 同名时遮蔽不恢复

- **类目**：compiler / 作用域
- **风险**：中（模块顶层 `for path : arr` 后模块命名空间永久失效）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_forin_module_shadow_restore.al 直跑绿 + 双轮套件绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

```al
import path
xs = [1]
for path : xs { }
<: path                  # 1（int，非模块命名空间）
path.toSlash("a/b")      # TypeError: expected object or string slot for CallMethod, got: int
```

SPEC §5.2.2 声称"模块级 import 的循环结束后重新解析回模块命名空间"，
实测模块顶层**不恢复**（SPEC 已同步改为"已知限制"）。函数作用域内对
模块级 import 的遮蔽同样不恢复（该例外 SPEC 原有记录）。

## 根因方向

`lang/c/compiler/stmt_control.cc`：循环结束清除元素符号的逻辑
（`:637-642`，`elemShadowsModuleNamespace` 分支）仅在 `elemSymbolIsNew`
（`:255,301`）时生效——模块顶层元素复用 import 既有符号槽位，
`elemSymbolIsNew == false`，清除不触发，元素存储落在 import 槽位。

## 修复方向

模块级 for-in 元素与 `importedNamespaceToModule_` 冲突时改走遮蔽临时槽，
或在循环结束时无条件恢复 import 绑定；恢复后 SPEC §5.2.2 的"恢复"表述
可以还原。
