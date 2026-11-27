# tofix_issue_122: 顶层早退守卫假分支跳转回填错落（模块静默假通过）

- **根因**: `return function Name(){}` 被 parser 隐式拆为 `Return(null) +
  Function(Name)` 两条兄弟语句（匿名字面量才是表达式，具名函数定义不是）。
  CompileFunction 尾部的配对启发式按**指令流相邻**判定：DefineFunc 的前一条
  指令是 `ReturnVal -1` 就交换两者并改写为值返回。当 `if (...) { ...; return }`
  守卫体内 void return 的**下一条模块语句是任意具名函数定义**时误命中，
  破坏有三处，全部没有诊断信息：
  ① 交换使守卫 JumpFalse 的回填目标（原本指向 DefineFunc，即"跳过 return"）
  落在换位后的 ReturnVal 上，假分支直接执行 return，模块以 rc=0 静默退出；
  ② `ReturnVal -1` 被改写为 `ReturnVal 0`（值返回），留下栈弹层错乱的隐患；
  ③ 具名函数的 StoreGlobal 被"无需 Store"分支一并丢弃。
- **修复**: ① 配对判据改为**基于 AST 的相邻性**：CallStmtHandler 作为单一漏斗追踪
  「前一条兄弟语句是否为 null Return」，仅当 `Return(null)+Function` 直接相邻
  时才置一次性的 `returnSplitPair_` 授权交换（compiler.h/compiler.cc）。守卫体内
  return 与后续函数定义在外层语句序列中是 `[If, Function]`，不再误配对。
  ② 交换时**重映射指向两个换位槽位的跳转目标**：指向 void return 的目标
  （语义为执行返回）跟随 ReturnVal 的新位置；指向 DefineFunc 的目标（CompileIf
  的「跳过 return」补丁）改为跳过值返回、落到其后。这样合法嵌套形态
  `if (cond) { return function foo(){} }` 的守卫语义同时得到保证。
- **验证**: #122 守卫 `tests/control_flow/test_if_return_try_body_execution.al`
  RED → GREEN（BODY-EXECUTED，rc=0）。审计期全部失败探针（m3/probe 系列）
  转为通过；合法 `return function(v){...}` 行为保持（42）；聚焦回归
  control_flow/functions/class/exception/jit 206/206 ×2 全部通过，零意外失败。
- **状态**: tofix（待审计方验收）
- **审计方验收（2026-10-02）**: resolved。守卫 RED→GREEN（BODY-EXECUTED rc=0）
  经实测确认；授权收窄为 AST 兄弟相邻（prevStmtNullReturn_ 逐语句复位，无跨表
  泄漏）；跳转重映射次序正确（dfIndex→end 先于 rvIndex→dfIndex）；
  `return; function f(){}` 的解析歧义属既有拆分语义，没有变化。全量双轮
  1066/1066 ×2 通过。
