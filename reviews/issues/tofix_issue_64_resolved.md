# tofix Issue #64: 为增强赋值的上标目标补上 StoreSubscript 发射

- **修复**: 2026-09-18（提交 `49d2b81f`）
- **对应 issue**: `issue_64_augassign_subscript_noop_20260917.md`
- **状态**: **resolved**（2026-09-19 审计方第二轮验收通过；首轮的阻塞项 conv_int_str 性能回归与微漂移已由 21a100d8 消除，A/B 复验通过）

## 根因与修复

`CompileAugAssign`（`lang/c/compiler/compiler.cc`）只处理 `ExprType_Name` 与
`ExprType_Attribute` 两类目标的写回，没有 `ExprType_Subscript` 分支，函数尾直接
`return true` 放行。RHS 的二元运算结果留在操作数栈上，被后续 PopBack 丢弃，
目标永远不会更新。

修复：新增 `ExprType_Subscript` 分支，二元运算后重新求值实体与下标，并发射
`Inst_StoreSubscript`（栈序 [value, entity, index]），与 Attribute 分支重载对象
的求值形态一致。依据是 SPEC §4.6.2/§16.6 的展开语义与 §8.4/§10.2 的元素赋值规则。

## 验证记录（开发方）

- 守卫 `tests/operators/test_augassign_subscript.al` 转正，在 fresh `.alc` 下验证。
  此前该目录缓存未清时曾误判修复未生效：守卫断言跑的是旧缓存字节码，清缓存后通过。
- 探针：`d["x"] += 2`、`d[k] *= 4`、`a[1] -= 5`、`a[0] /= 2`（float 化）全过；
  `-j=disable` 与 JIT 双模式一致；`test_augassign_targets.al`（Name/属性/extern
  十算子）无回归。
- 全量回归见汇总：主套件双轮 909/910 + SPEC 371/371，唯一失败项是 mem_suite
  macOS VmRSS 的既有误判。
