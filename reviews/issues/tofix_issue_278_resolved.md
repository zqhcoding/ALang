# tofix_issue_278: 括号三元右操作数编译产物损坏，修复为分支落点融合守卫

- **对应 issue**: `issue_278_ternary_paren_operand_20261110.md`
- **状态**: resolved（2026-11-10 审计方验收通过）。守卫 `test_ternary_paren_operand.al` 转绿（清 `.alc` 后 rc=0），增补形态守卫 `test_ternary_paren_operand_forms.al` 全绿；验收注记见 issue 单
- **修复提交**: `c89f01e9` fix(compiler): keep bytecode fusions out of branch targets
- **日期**: 2026-11-10

## 根因

`36 - (flag ? 2 : 3)` 编译为 `LoadConst 36; LoadLocal flag; JumpFalse L; LoadConst 2;
Jump E; L: LoadConst 3; E: BinarySub; ReturnVal`。`BinaryConstFusionPass` 把
`LoadConst 3 + BinarySub` 融合为 `BinarySubConst(3)`，而 `BinarySub` 是真分支 `Jump`
的落点：真分支到达时栈顶是三元真值（2）而非融合常量（3），融合指令就地替换栈顶，
计算出 `2-3=-1`（期望 `36-2=34`），且左操作数 `36` 残留在栈上（栈形状永久多一项）。
假路径（JumpFalse 落在融合后指令上）语义等价（33 正确），仅真路径损坏。

- `return` 语境：静默错值（-1），无诊断；
- 调用实参语境：栈错位引发与现场无关的虚假运行时错误（`type() requires exactly
  1 argument` / `invalid intrinsic`，随栈内容漂移）；
- 四种条件形态（参数/表达式/全局/字面量）全部命中；三元直接作调用实参不受影响
  （没有后续二元运算就没有融合窗口）。

单内"条件为局部变量正确"的对照不准确：本机复验同形态同样损坏（守卫第三断言
`SubParenLocal` 亦 RED），只是单内对照探针形状恰好未触发融合。

## 修复内容（lang/c/compiler/pass/bytecode_passes.cc）

`IsBranchTarget`（每候选 O(n) 扫描）升级为 `CollectBranchTargets` 预计算位图
（每 code 一次 O(n)，查询 O(1)），覆盖 Jump/JumpTrue/JumpFalse/ForInAdvance/
CompareJumpTrue/False/CompareLocalConst/LocalJumpFalse/TryEnter catchPc
（最后一项为旧助手漏覆盖的异常派发落点）。

各融合 pass 按"仅守卫重入不等价的被消费下标"原则加守卫：

- `BinaryConstFusionPass`：守卫 i+1（核心修复）。窗口起点豁免：重入等价
  （pop-top+const-op ≡ push-const+pop-two），故 join 落在 LoadConst 上的
  `(c?1.5:2)*3` 合法融合保留；
- `IncLocalFusionPass` / `ArithLocalFusionPass` / `ArithAugLocalFusionPass`：
  守卫 i+1..i+3；起点豁免（循环回边落在 LoadLocal 上是热路径的存在意义）；
- `CompareLocalLocalFusionPass` / `CompareJumpFusionPass` Pattern1：守卫
  i+1..i+3（Pattern2 的 Compare+Jump 是纯比较重算，在任意下标重入都等价，不加）；
- `TailCallOptimizationPass` / `LoadLocalAttrImmFusionPass`：守卫 i+1；
- `ReturnFusionPass` / `LoadAttrReturnFusionPass`：既有守卫迁移到位图实现；
- `CallMethodImmFusion` / `LoadLocalStoreAttrImmFusion`：arg-push 原样拷贝，仅
  消费两端点，不存在合法重入场景，不加守卫；`StoreLocalFast` / `AttrImmFusion` 为
  1:1 重写无 hazard；
- `TypeSpecializeBinaryPass` 虚拟类型栈在 join 点会被污染（产生错误特化），但运行时
  `Binary*Int` 变体带类型守卫与回退（实测 4.5/6 正确），仅损失优化机会，本轮不改。

## 新增守卫（开发方）

`tests/operators/test_ternary_paren_operand_forms.al`：表达式/全局/字面量条件、
调用实参语境、循环内 `acc = acc - (flag ? 2 : 3)`（融合窗口 × 三元 join 组合）、
join-on-const 融合保留对照（`(flag ? 1.5 : 2) * 3` = 4.5/6）、比较条件 × 算术。
审计方守卫 `tests/operators/test_ternary_paren_operand.al` 未动，随修复转绿。

## 验证

- 守卫直跑全过（fresh 与缓存双形态）：`-b=disable` 与缓存加载 rc=0；
- dump 对照：`36 - (flag ? 2 : 3)` 不再融合（`LoadConst 3; BinarySub` 保留）；
  `36 - flag` 直线形态不回归；`(flag ? 1.5 : 2) * 3` 仍融合且结果正确；
  循环增量 `IncLocal` / 循环条件 `CompareLocalConstJumpFalse` / `LoadLocalReturn`
  融合全部保留（热路径零损失）；
- 全量套件六轮全绿：1299/1299 + 1270/1270 + 1269/1269 + 273/273 + 60/60 + 60/60；
- benchmark `--al-only --c-only`：正确性全匹配 C；对照 baselines.md 无回归
  （binop_int 8<10、cmp_jump 24<25、char_at 193<204、class_instantiate 611<1022、
  gc_pause 121<140）。
