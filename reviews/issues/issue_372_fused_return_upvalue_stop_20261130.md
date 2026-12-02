# Issue #372: [vm·高] BinaryAddReturn 不关闭 upvalue（闭包悬垂）；LoadLocalReturn 模块级不停机；融合 return 跳过返回类型检查

- **分类**: VM 融合指令（返回路径）
- **风险**: 高（闭包变量悬垂/UAF；模块级 `return 局部变量` 后代码继续执行；返回注解检查被跳过）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 6a6bbd2c：BinaryAddReturn 补 CloseUpvaluesForFrame/FinishGraph/返回类型检查（镜像 InstReturnVal 慢路径语义与顺序）；LoadLocalReturn 模块级分支补 pc=instsCount 停机与同型检查；两个融合 return 的函数帧路径统一走注解校验 + FinishGraph + upvalue 关闭。A/B 实证：旧二进制闭包跨调用别名（p1.get() 读到 p2 的写值 2）、模块级 `return total` 后继续打印、注解融合 return 静默返回错型值；修复后三者全拒。守卫 tests/functions/test_return_upvalue_close.al（经模块 holder 逃逸闭包 + 双局部相加保持 BinaryAddReturn 形态——`n + 0` 会被编译器折叠成 BinaryAddConst 使融合不发生）、tests/control_flow/test_module_return_local.al + .expected（//EXIT_CODE=0，期望零输出）、tests/type_annot/test_fused_return_type_check.al（动态来源值绕过编译期推断）。焦点回归 7 类三模式轮全绿）

## 现象

1. `BinaryAddReturn` 帧弹出路径无 `CloseUpvaluesForFrame`（基础快路径与兄弟 LoadLocalReturn 都有）：以 `return a + b` 结尾且建了闭包的函数，open upvalue 直指已弹帧槽，下一次调用复用槽位后闭包读到别帧数据；协程 park 触发 ClearDeadFrame 后 upvalue 指针悬垂。
2. `LoadLocalReturn` 模块级分支不置 pc（基础 ReturnVal 置 instsCount 使中段 return 停机；同文件 BinaryAddReturn 置）→ `total = 1; return total; <: "after"` 继续打印。
3. 两个融合 return 均不做返回类型注解检查、不做 FinishGraph（基础慢路径两者都做）。

## 影响

闭包 + 表达式 return 是惯用形态；静默 UAF 与静默继续执行。

## 修复方向

补 upvalue 关闭与 pc 置位；补返回类型检查与 FinishGraph（或融合前排除有注解/graph 的函数）。守卫：闭包 + `return a+b`、模块级 `return 局部`、注解函数融合 return 三守卫。
