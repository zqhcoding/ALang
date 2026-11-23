# tofix_issue_314 — 类体成员访问初始化器末段泄漏进必填属性表（已闭环）

- **状态**: resolved（2026-11-23 同会话修复落树 + 聚焦套件复验通过）
- **登记日期**: 2026-11-23
- **关联**: `issue_314_class_body_member_access_attr_leak_20261123.md`（本档案
  与该单、`issue_315_alc_buildid_opcode_only_fingerprint_20261123.md` 同批落
  树）；下游复现 `1d98e3d3`
  （`tests/class/test_class_body_attr_crossmod_const.al`）；守卫另含
  `test_class_body_attr_crossmod_const_named.al`、
  `tests/class/cross_module_import/test_class_attr_init_member_access_import.al`、
  `test_class_bare_attr_must_provide.al`+`.expected`

## 定案

类体属性初始化器中的成员访问表达式（`cap = lib.CAP` 裸形态、
`caps = [lib.CAP]` 列表形态）由 `CompileAttribute` 通用路径把末段注册进当前
代码符号池（LoadAttr 操作数）；类体初始化器在类代码上下文编译，末段进入类
符号池。实例化点构造检查（同单元顺序路径 + 导入类表）扫描全部类符号（仅排
除方法/嵌套类），末段无常量、无 StoreLocal → 判为必填属性 → 零参构造报
"initializer must provide value for attribute 'CAP'"。

**归属**：预存缺陷，非跨模块属性初始化器修复提交引入——`4bbccf123~1`
（a5c361592）临时 worktree 全量构建跑同一复现，同签名确定性失败。该提交改
变 opcode 表指纹 → 下游 `.alc` 强制重建 → 被陈旧缓存掩蔽的泄漏浮出（11-18/
11-19 编译器行为变更均不触发重建，指纹只覆盖 opcode 表；缺口另立 issue_315，
open）。

## 修复内容

- `expr_call.cc` 同单元顺序构造路径：嵌套类占位后按 `classAttrNames` 过滤，
  非属性符号（成员访问末段）不占构造槽位、不进必填检查；push 数与
  `NewObject` 操作数保持一致；
- `module_import.cc` `ComputeImportedClassInits`：同样过滤（导入类表，AUI
  实际命中面）；`classAttrNames` 已序列化进 `.alc`，缓存加载模块过滤一致；
- 真实裸属性的必填报错契约不变（守卫钉）。

## 复验（macOS arm64 release）

- 下游复现 `test_class_body_attr_crossmod_const.al`：修复前 exit=1 → 修复后
  PASS；
- 新增守卫：命名构造、导入类表路径（零参/位置覆盖/默认值回读）、裸属性报错
  契约，全部 PASS；
- 聚焦套件：class + class/cross_module_import + module + module_dedup +
  SPEC + C++ UT + GC Memory + Cache 一致性，3 轮（主/单 worker/
  forced-parallel）185/185 全绿。

## 遗留 / 下游收口

- 缓存指纹覆盖缺口（issue_315）待定案方向（纪元常量 vs 源内容哈希），本单
  不触碰；
- 下游（FA/AUI）：部署本修复后 ut_caps_gate 重跑即可收口；生产代码
  SetRequiredCaps 动态槽不受影响；
- 下游其它陈旧缓存掩蔽的编译器行为面可能继续浮出——升级 ALang 后建议按
  opcode 表变更即全量重建缓存（现状自动），并在排障时先排除缓存纪元差。
