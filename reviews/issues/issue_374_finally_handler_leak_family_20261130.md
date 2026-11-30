# Issue #374: [vm·高] finally 处理器泄漏家族（catch 路径 exit 不弹处理器；finally 内 throw 双执行；外层 finally exit 重处理；兄弟 catch 互捕；graph 边界）

- **分类**: 编译器 try/finally（控制流）
- **风险**: 高（泄漏的 stale handler 吞掉同函数后续异常 / finally 体执行两次 / 兄弟 catch 捕获本应传播的异常——静默改变异常流向）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证编译器侧 activeHandlers=0 与运行期 armed 的错位；P1 批次）

## 家族清单

1. catch 路径的内联 finally 副本以 `activeHandlers = 0` 编译，但运行期该 try 的 finally（与未匹配兄弟 catch）仍在臂上：其中的 break/continue/return 只弹 activeHandlers（0）→ 处理器泄漏到帧尾；同函数后续异常被路由进旧 finally/兄弟 landing pad。其中 throw 使 finally 执行两次（或落兄弟 catch）。
2. 外层 finally 内的 break/continue/return 重启退出枚举：已退出的内层 try 再次 TryExit + 内层 finally 再次内联（双执行）；栈空时 TryExit 静默 no-op，栈非空时静默弹出无关外层处理器。
3. 同 try 内前序 catch 体抛出的异常被后续兄弟 catch 捕获（应离开整个 try 语句）。
4. `CompileGraph` 不清 `enclosingTries_/tryDepth_`（函数/方法边界清）：try 内定义的 graph 之 return 把外层 TryExit/finally 副本编进 graph 字节码。

## 修复方向

catch 路径 finally 副本按运行期真实在臂数发射退出弹栈；退出枚举加"本副本已处理"层标记；catch 体运行前弹兄弟 handler；graph 边界清空。守卫：四形态各一（finally 内 break/throw、嵌套 finally exit、兄弟互捕、try 内 graph return），断言异常流向与 finally 执行次数。
