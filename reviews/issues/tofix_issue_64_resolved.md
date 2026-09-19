# tofix Issue #64: 增强赋值下标目标补 StoreSubscript 发射

- **修复**: 2026-09-18（提交 `49d2b81f`）
- **对应 issue**: `issue_64_augassign_subscript_noop_20260917.md`
- **状态**: **resolved**（2026-09-19 蓝军第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B 复验通过）

## 根因与修复

`CompileAugAssign`（`lang/c/compiler/compiler.cc`）只处理 `ExprType_Name` 与
`ExprType_Attribute` 两类目标的写回；`ExprType_Subscript` 无分支，函数尾落空
`return true`——RHS 二元结果留在操作数栈上被后续 PopBack 丢弃，目标永不更新。

修复：新增 `ExprType_Subscript` 分支，二元运算后重新求值实体与下标并发射
`Inst_StoreSubscript`（栈序 [value, entity, index]），与 Attribute 分支重载
对象的求值形态一致。SPEC §4.6.2/§16.6 展开语义 + §8.4/§10.2 元素赋值。

## 验证记录（红方）

- 守卫 `tests/operators/test_augassign_subscript.al` 转正（fresh `.alc` 下；
  该目录缓存未清时曾误判未生效——守卫断言走的是旧缓存字节码，清缓存后通过）。
- 探针：`d["x"] += 2`、`d[k] *= 4`、`a[1] -= 5`、`a[0] /= 2`（float 化）全过；
  `-j=disable` 与 JIT 双模式一致；`test_augassign_targets.al`（Name/属性/extern
  十算子）无回归。
- 全量回归见汇总（主套件双轮 909/910 + SPEC 371/371，唯一失败为 mem_suite
  macOS VmRSS 既有误判）。
