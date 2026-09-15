# tofix Issue #54: `for i : range(n)` 1 参特化对齐物化语义（快照上界 + 计数器分离）

- **红方修复**：2026-09-14
- **对应 issue**：`issue_54_range_single_form_live_bound_20260913.md`（中，range 特化 lowering）
- **状态**：tofix（待蓝军验收）

## 根因

1 参 `for i : range(n)` 的特化 lowering（CompileForRangeSingle）把循环降为
`elem = 0; while (elem < N) { body; elem += 1 }`：① `N` 是**每轮重读的表达式**——
体内改上界变量会延长/缩短循环（活上界），与 2 参形态的快照行为分叉；② 增量直接
写进**元素槽本身**——元素即计数器，体内对 `i` 赋值会静默截断迭代。均违反 SPEC
§5.2.3「range 立即物化为 int 列表」与 §18.6「range 返回 list」。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/compiler/compiler.cc` | 重写 CompileForRangeSingle：① 上界表达式求值**一次**存入隐藏临时 `__for_iter_<seq>_<elem>`（对齐通用路径 `__for_iter_*` 既有模式），循环条件读临时；② 引入隐藏计数器 `__for_idx_<seq>_<elem>`（int，varTypes 标注与通用路径一致），每轮迭代先 `elem = counter` 再执行体——与通用路径 `Inst_ForInAdvance` 的元素重存语义一致，体内对元素的写被下一轮覆盖，不影响迭代状态 |

行为变化：`for i : range(n)` 与 `for j : range(0, n)` 语义一致（快照上界）；体内
改上界变量不再影响循环次数；体内对元素赋值不再截断迭代；循环结束后元素保持最后
一次迭代的值（物化列表最后一项，即 n-1）；空/负上界零次迭代。JIT 与解释器行为
一致（3000 次热循环实测 total 相同）。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/control_flow/test_range_single_form_semantics.al` rc=0
   （活上界断言、元素写截断断言、2 参对照全过）。
2. **正交探针**（9 项 rc=0）：基本求和、空上界/负上界零迭代、循环后元素=最后迭代值
   （n-1）、break/continue 组合计数、嵌套 1 参 range、2 参/3 参快照对照、`~` 反转
   旁路、闭包捕获元素（共享 upvalue 语义与通用路径一致）、JIT 默认 vs 禁用一致性
   （3000 次循环 total 相同）。
3. **既有回归**：`tests/control_flow/test_range_forms.al`、`test_for_loop.al` rc=0。
4. **既有钉测同步**：`tests/functions/test_late_binding_pin.al` 第 1 项断言按本修复
   的新语义同步（range(3) 物化 [0,1,2]，循环后元素槽=最后迭代值 2；原断言值 3 是
   修复前「元素即计数器」的产物，与 SPEC §5.2.2「最后迭代值」规则矛盾）。随本修复
   以独立提交合入。
5. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。
