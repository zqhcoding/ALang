# Issue #314 — [编译器/高] 类体成员访问初始化器把末段泄漏进必填属性表：零参构造报 "initializer must provide value for attribute 'CAP'"

- **分类**: 编译器（类符号池 × 构造点必填检查）
- **风险**: **高**（类体 `cap = lib.CAP` / `caps = [lib.CAP]` 形态零参构造确定性失败；AUI ut_caps_gate 两类命中）
- **日期**: 2026-11-23
- **状态**: resolved（2026-11-23 同会话修复并验证：构造点扫描按 `classAttrNames` 过滤；
  下游复现 `tests/class/test_class_body_attr_crossmod_const.al`（1d98e3d3）转绿；
  class+cross_module_import+module+SPEC+UT/GC-Mem/Cache 套件全绿。修复档案
  `tofix_issue_314_resolved.md`）

## 现象（实测）

类体属性初始化器含跨模块成员访问（裸形态 `cap = lib.CAP`、列表形态
`caps = [lib.CAP]`）时，实例化点报：

```
[AL2001] initializer must provide value for attribute 'CAP' (class 'Direct' has no default value)
```

成员访问末段 `CAP` 泄漏进类的必填属性表。复现：`1d98e3d3`
（`tests/class/test_class_body_attr_crossmod_const.al`，修复前 exit=1）。

## 归属确定（worktree 构建实证）

- 在 `4bbccf123~1`（a5c361592，跨模块属性初始化器修复落树前、编译器与
  11-19 时代一致）临时 worktree 全量构建，跑同一复现：**同样确定性失败**
  （同签名 [AL2001]）。泄漏预存，非该提交引入；
- 该提交只改变了 `CompilerBuildId`（opcode 表哈希）→ 下游 `.alc` 缓存首次
  强制重建 → 长期被陈旧缓存掩蔽的泄漏浮出。11-18/11-19 的编译器行为变更
  均不触发缓存重建（指纹只覆盖 opcode 表），下游陈旧缓存一直按旧字节码
  派生构造表——这是"11-20 构建通过"的唯一自洽解释；
- 缓存指纹的覆盖缺口另立 `issue_315`（open）。

## 根因

1. `CompileAttribute` 通用路径（`expr_binary.cc`）以 `AddSymbol(attrName)`
   把成员访问末段注册进**当前代码**符号池（作 LoadAttr 操作数）；类体初始
   化器在类代码上下文编译 → `CAP` 进入类符号池；
2. 实例化点构造检查扫描**全部类符号**（仅排除方法/嵌套类）：
   同单元顺序路径（`expr_call.cc` 符号序扫描）与导入类表
   （`module_import.cc` `ComputeImportedClassInits`）——`CAP` 无常量、无
   StoreLocal → 判为必填属性 → 零参构造报错。

## 修复

两处构造表扫描按 `classAttrNames`（真实属性白名单，含继承属性；已序列化进
`.alc`，缓存加载模块同样可用）过滤：

- `expr_call.cc` 同单元顺序路径：嵌套类占位后、属性值查找前，非
  `classAttrNames` 成员直接跳过（不占构造槽位，push 数与 `NewObject`
  操作数保持一致）；
- `module_import.cc` `ComputeImportedClassInits`：同样过滤（导入类表路径，
  即 AUI 实际命中的那条）。

真实裸属性（无初始化器）的必填报错契约不变。

## 复现测试

`tests/class/test_class_body_attr_crossmod_const.al`（1d98e3d3 下游复现，转绿）、
`tests/class/test_class_body_attr_crossmod_const_named.al`（命名构造）、
`tests/class/cross_module_import/test_class_attr_init_member_access_import.al`
（导入类表路径：零参/位置/默认值回读）、
`tests/class/test_class_bare_attr_must_provide.al`+`.expected`
（真裸属性报错契约的固定用例）。
