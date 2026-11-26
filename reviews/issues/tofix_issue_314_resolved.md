# tofix_issue_314 — 类体成员访问初始化器末段泄漏进必填属性表（已结案）

- **状态**: resolved（2026-11-23 同一会话内完成修复并提交进树，聚焦套件复验通过）
- **登记日期**: 2026-11-23
- **关联**: `issue_314_class_body_member_access_attr_leak_20261123.md`（本档案
  与该单、`issue_315_alc_buildid_opcode_only_fingerprint_20261123.md` 同批
  提交）；下游复现 `1d98e3d3`
  （`tests/class/test_class_body_attr_crossmod_const.al`）；守卫另含
  `test_class_body_attr_crossmod_const_named.al`、
  `tests/class/cross_module_import/test_class_attr_init_member_access_import.al`、
  `test_class_bare_attr_must_provide.al`+`.expected`

## 定案

类体属性初始化器中的成员访问表达式（`cap = lib.CAP` 裸形态、
`caps = [lib.CAP]` 列表形态）由 `CompileAttribute` 通用路径把末段注册进当前
代码符号池（LoadAttr 操作数）。类体初始化器在类代码上下文编译，末段因此进入
类符号池。实例化点构造检查（同单元顺序路径 + 导入类表）扫描全部类符号（仅排
除方法/嵌套类），末段既无常量也无 StoreLocal，于是被判为必填属性，零参构造
报 "initializer must provide value for attribute 'CAP'"。

**归属**：这是预存缺陷，不是跨模块属性初始化器修复提交引入的。在
`4bbccf123~1`（a5c361592）建的临时 worktree 上做全量构建，跑同一复现，
得到同一签名的确定性失败。该提交改变了 opcode 表指纹，下游 `.alc` 因此强制
重建，被陈旧缓存掩蔽的泄漏暴露出来。11-18/11-19 的编译器行为变更都不触发
重建，因为指纹只覆盖 opcode 表。这个缺口另立 issue_315，状态 open。

## 修复内容

- `expr_call.cc` 同单元顺序构造路径：嵌套类占位后按 `classAttrNames` 过滤，
  非属性符号（成员访问末段）不占构造槽位、不进必填检查；push 数与
  `NewObject` 操作数保持一致；
- `module_import.cc` `ComputeImportedClassInits`：做同样过滤（导入类表，即
  AUI 实际命中的路径）；`classAttrNames` 已序列化进 `.alc`，缓存加载模块的
  过滤行为一致；
- 真实裸属性的必填报错契约保持不变，已有守卫用例覆盖。

## 复验（macOS arm64 release）

- 下游复现 `test_class_body_attr_crossmod_const.al`：修复前 exit=1 → 修复后
  PASS；
- 新增守卫：命名构造、导入类表路径（零参/位置覆盖/默认值回读）、裸属性报错
  契约，全部 PASS；
- 聚焦套件：class + class/cross_module_import + module + module_dedup +
  SPEC + C++ UT + GC Memory + Cache 一致性，3 轮（主/单 worker/
  forced-parallel）185/185 全绿。

## 遗留 / 下游收尾

- 缓存指纹覆盖缺口（issue_315）的定案方向（纪元常量 vs 源内容哈希）未定，
  本单不触碰；
- 下游（FA/AUI）：部署本修复后重跑 ut_caps_gate 即可收尾；生产代码
  SetRequiredCaps 动态槽不受影响；
- 其它被陈旧缓存掩蔽的编译器行为差异可能在下游继续暴露。升级 ALang 后，建议
  按 opcode 表变更即全量重建缓存（现状已是自动行为），排障时先排除
  缓存纪元差。
