# tofix Issue #59: spec-ambiguous 四项作用域/函数语义定案写入 SPEC

- **开发方修复**：2026-09-14（按 issue 定案建议落地：四项均按现状文档化）
- **对应 issue**：`issue_59_scope_semantics_ambiguities_20260913.md`（低，SPEC 歧义打包单）
- **状态**：tofix（待审计方验收）

## 内容

实现无改动（四项行为均自洽，且都已有固定测试）；本单只把定案写进 SPEC，并新增对应的 SPEC 看护用例：

| 项 | 定案 | SPEC 位置 | 新增 SPEC 看护 |
|---|---|---|---|
| A1 | 作用域以函数为界，块（if/while/for 体、裸 `{}`）不引入新作用域，块内读写外层变量就地生效 | §3.4 新增「块不引入新作用域（函数级作用域模型）」小节 | `tests/SPEC/3_variables/4_scope/test_block_scope_model.al` |
| A2 | 容器（list/dict/set/bytes/对象）参数按引用传递，原位修改对调用方可见；参数整体重赋值只影响局部绑定；标量按值 | §6.2.3 增补「容器按引用传递」段 + 示例 | `tests/SPEC/6_functions/2_parameters/4_mutation/test_container_param_reference.al` |
| A3 | extern 解析顺序：父函数局部 → 模块全局 → 均不存在则创建模块全局（无诊断） | §6.7 新增「extern 不存在的名字 = 创建模块级全局」段 + 示例 | `tests/SPEC/6_functions/7_extern/1_scope/test_extern_creates_global.al` |
| A4 | for-in 元素复用同名既有绑定（含参数，无每轮新作用域），循环后保持最后迭代值 | §5.2.2 注意清单增补一条 | `tests/SPEC/5_control_flow/2_loop/2_for_in/test_for_in_reuses_binding.al` |

原有的固定测试（tests/control_flow/test_block_scope_visibility.al、test_shadowing_basics.al、
tests/functions/test_container_param_semantics.al、test_extern_edges.al）保持不变，继续生效。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. 新增 4 个 SPEC 看护用例，rc=0。断言覆盖：A1 的三种块形态存活与就地写、A2 的 append/下标写/
   dict 写可见、重赋值不可见、标量按值，A3 的创建后跨函数共享，A4 的参数复用槽位、
   局部复用与最后迭代值。
2. 全量回归见 `reviews/issues/summary.md` 阶段 5 节。
