# 阶段 5 报告：作用域、函数、控制流专项

- **日期**: 2026-09-13
- **基线**: `d47e18054`（含红方先行合入的外层作用域写入修复）；主套件 795/795 + SPEC 351/351
- **覆盖模块**: `lang/c/parser/parser.cc`、`lang/c/compiler/compiler.cc`、`lang/c/vm/vm.cc`（Frame/upvalue/InstCall*/Jump/协程）
- **SPEC 依据**: §3.4、§5 全节、§6 全节、§13 协程

## 1. 总览

- 新增测试 **37 用例 + 7 .expected**：`tests/control_flow/` 17+3、`tests/functions/` 12+3、`tests/coroutine/` 8+1。全部 assert 驱动；RED 守卫钉期望终态（修复后免改转正）。
- 立单 **9 张（#51–#59）**：高 3、中 2、低 4（其中 #59 为 spec-ambiguous 定案建议打包单）。
- ASan 验证：13 个闭包/协程/extern 用例 + 4 个 GC upvalue/coro 用例 0 Sanitizer 报告——**「闭包无泄漏」完成判定达成**。
- 全量双轮回归：**820/832 两轮一致**（795 基线 + 37 新用例精确对账），SPEC 351/351 ×2，Cache 双套件 PASS。

## 2. 缺陷清单（按风险降序）

| # | 风险 | 标题 | SPEC 引用 | 源码证据 | 守卫 |
|---|---|---|---|---|---|
| 51 | 高 | 循环内嵌套/匿名函数 break/continue 跨 code object 破坏外层指令流（运行期 constant pool IndexError） | §5.3、§6.5 | compiler.h:594-595、compiler.cc:3783/3258-3262 | tests/control_flow/test_break_in_nested_func.al(+.expected)、test_break_in_anon_func.al(+.expected) |
| 52 | 高 | try 体内 break/continue 弹掉 handler → 循环后同 try 区域 throw 逃逸 catch（continue 末轮同族） | §5.3、§20 | compiler.cc:3762-3766/3796-3800、vm.cc:14816-14821 | tests/control_flow/test_break_in_try_body.al、test_continue_in_try_last_iter.al |
| 53 | 高 | 全尾 if-return 函数缺隐式 void return → 调用方栈下溢 `stack is empty` | §5.4.6、§18.2 | compiler.cc:53-56/2145-2157、vm.cc:15989-16005 | tests/functions/test_implicit_void_return.al |
| 54 | 中 | `for i : range(n)` 1 参特化活上界 + 元素即计数器（违反 §5.2.3 物化、与 2 参分叉） | §5.2.3、§18.6 | compiler.cc:3327/3642-3782 | tests/control_flow/test_range_single_form_semantics.al |
| 55 | 低 | NUL 开头非空字符串条件判 falsy（strlen 真值） | §4.5、§9.3 | vm.cc:10788/10851 | tests/control_flow/test_nul_string_truthiness.al |
| 56 | 中 | 故障协程可见性三形态：.result 非幂等 / 可捕性竞速 / 无故障态（含定案建议） | §13.6（(b)(c) 未定义） | vm.cc:11825-11831、16092-16117 | tests/coroutine/test_coro_fault_result_idempotency.al、test_coro_fault_unobserved_fatal.al(+.expected) |
| 57 | 低 | pos-after-kw 仅 warning + 静默致命 rc=1（#14 消息质量同族） | §6.3.5 | parser.cc:625 | tests/functions/test_positional_after_keyword.al(+.expected) |
| 58 | 低 | 下标后直接调用 `arr[0]()` 解析拒绝（括号绕行可用） | §6.3.3 | parser.cc 后缀链 | tests/functions/test_subscript_call.al |
| 59 | 低 | spec-ambiguous 四项打包（块级作用域/容器参数引用/extern 未知名/for-elem 复用绑定），均已钉测 | §3.4、§6.2.3、§6.7、§5.2.2 | — | test_block_scope_visibility.al、test_container_param_semantics.al、test_extern_edges.al、test_shadowing_basics.al |

## 3. 期间事项

- 红方于审计期间先行合入 `d47e18054`（外层作用域写入统一 extern 规则 + SPEC §6.7 刷新），覆盖蓝军独立探明的「读后赋值写穿 global」假设——转为验证随行守卫 `tests/functions/test_extern_write_semantics.al`（PASS），未重复立单。
- 蓝军按纪律未改任何实现代码；#51/#52/#54 的修复方案已附 issue（最小 diff 路线），#56/#59 含定案建议待所有者裁决。

## 4. 正向钉测覆盖（新增，全 PASS）

- **控制流**：短路求值副作用计数 + 结果二态性、range 三形式/负步长/step=0/空区间、dict/set 直迭代 TypeError、真值矩阵（0/0.0/void/""/"0"/容器 TypeError）、块级可见性（函数级作用域模型）、遮蔽/for-elem 复用绑定、重注解语义、前向引用可捕 NameError、5 层嵌套 break/continue patching、迭代器改绑活视图（缩短截断/延长扩展）。
- **函数**：kwargs 负向全套（未知 kw/重复/缺必选——均可捕获 + 消息钉测 + 体不执行证明）、多返回值边界（少目标丢弃/超目标 IndexError/标量 TypeError/swap/求值一次）、默认参数负向（负字面量/表达式 → 编译期拒绝，既有文档行为钉测）、晚绑定钉测 + 闭包 upvalue 帧后共享写、返回类型多样性（type().name 七型）、extern 边角（逗号列表/后置声明/未知名建全局/闭包写全局）、const/static/inline 静默忽略、容器参数引用语义。
- **协程**：状态矩阵（ready/suspended/done + .done 契约，main-yield 确定性观察）、yield×try/while、协程×闭包 upvalue 跨切片读写、waitGroup 边角（超额 done ValueError/add(-1)/阻塞唤醒/双等待者）、嵌套协程确定性、异常传播消息格式钉测。

## 5. 回归与验证

- 双轮 `--double`：**820/832 两轮一致**（Round1 cache 创建 = Round2 cache 加载，无缓存分叉）。失败 12/轮 = 9 个本阶段 RED 守卫（与 #51-#56/#58 台账精确一致）+ `http/test_http_post_streaming_large`（瞬态，standalone 3/3 过）+ `gc/test_gc_bigstring_container_churn`（负载敏感，standalone 3/3 过）+ `gc/mem_suite`（macOS VmRSS 监控已知误判，非真实泄漏）。
- SPEC 351/351 ×2；Cache Consistency + Flat-Name PASS。
- ASan（`build.sh -A`，PYTHON_BIN=Homebrew）：闭包/upvalue/协程 17 用例 0 Sanitizer 报告。
- 未改实现，无 benchmark 义务；release 重建后 binary 行为与基线一致。

## 6. 遗留疑问 & SPEC 歧义点

1. #56 (b)(c)：无人观察的协程故障 = 进程死亡（Go 式）；故障协程无独立状态值——定案建议已附 issue，待所有者裁决后刷 §13。
2. #59 四项歧义（块级作用域声明、容器参数引用语义、extern 未知名建全局、for-elem 复用绑定）——建议全部按现状文档化。
3. `&&`/`||` 结果二态性沿用阶段 3 已记录歧义（本轮补钉测 test_short_circuit_effects.al），未重复立单。
4. 观察项（不立单）：`return 1,` 尾随逗号静默为 `[1]`；`a, b = [1,2,3]` 静默丢弃第三元素（§3.2.1「少目标」语义兼容）；`extern` 后置声明不重绑（§6.7.1 已文档化，实测一致）。

## 7. 结论

完成判定逐项达成：闭包无泄漏（ASan 0 报告）✓；break/continue 正确性暴露 2 个高危缺陷并附守卫与修复方案 ✓；场景数 ≥15（37 用例，其中 9 RED + 28 钉测/守卫）✓；缺陷全部立单并汇总 ✓。**建议进入阶段 6（运算符、内置函数、容器专项）**。
