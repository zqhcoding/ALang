# Issue #372: [vm·高] BinaryAddReturn 不关闭 upvalue（闭包悬垂）；LoadLocalReturn 模块级不停机；融合 return 跳过返回类型检查

- **分类**: VM 融合指令（返回路径）
- **风险**: 高（闭包变量悬垂/UAF；模块级 `return 局部变量` 后代码继续执行；返回注解检查被跳过）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

## 现象

1. `BinaryAddReturn` 帧弹出路径无 `CloseUpvaluesForFrame`（基础快路径与兄弟 LoadLocalReturn 都有）：以 `return a + b` 结尾且建了闭包的函数，open upvalue 直指已弹帧槽，下一次调用复用槽位后闭包读到别帧数据；协程 park 触发 ClearDeadFrame 后 upvalue 指针悬垂。
2. `LoadLocalReturn` 模块级分支不置 pc（基础 ReturnVal 置 instsCount 使中段 return 停机；同文件 BinaryAddReturn 置）→ `total = 1; return total; <: "after"` 继续打印。
3. 两个融合 return 均不做返回类型注解检查、不做 FinishGraph（基础慢路径两者都做）。

## 影响

闭包 + 表达式 return 是惯用形态；静默 UAF 与静默继续执行。

## 修复方向

补 upvalue 关闭与 pc 置位；补返回类型检查与 FinishGraph（或融合前排除有注解/graph 的函数）。守卫：闭包 + `return a+b`、模块级 `return 局部`、注解函数融合 return 三守卫。
