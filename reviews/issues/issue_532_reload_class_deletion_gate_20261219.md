# Issue #532: [reload·中低] 结构门漏检"整个类被删除"

- 类别：模块热重载
- 风险：中低（与门禁宣称的"任何增删都拒绝"不符；旧代类值滞留命名空间）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；守卫已由审计方改为单进程两段 reload 的形态，2026-12-22 开发方直跑 PASS。修复记录见 reviews/issues/tofix_issue_532.md）

## 现象（实测，macOS arm64 release，自子进程）

v1 含 `class Helper { tag = 1 }`，v2 整体删除该类后 `reload("lib")` 成功（无 changed-structurally 拒绝），`lib.Helper` 仍为旧代类值。b7398a263 已把方法集改为双向比较，但"整个类被移除"不在遍历面内（只遍历 newCodes 的 CodeClass）。

## 复现测试用例

`tests/module/hotreload/test_hot_reload_class_deletion_gate.al`（守卫已写入仓库，当前 RED：`deleting a whole class passed the structure gate`）。

## SPEC 引用

§15.2（结构变更门禁：属性/方法/访问器/weak/基类任何增删都拒绝——类级删除未列）。

## 源码证据

`lang/c/vm/core/import.cc:741-803`（CheckModuleStructureCompatible 只遍历新版 CodeClass）。

## 修复方向

门禁补"旧有类在新版缺失"分支（与类新增分支对称）；被删类按方案处理（拒绝 reload，或按声明移除并拒绝对旧值的后续绑定）。SPEC 同步。
