# tofix_issue_244: extern + 多重赋值目标为死存储（外层绑定不更新）

- **状态**: tofix（2026-11-02 修复已入库，待审计方验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_244_extern_multiassign_dead_store_20261102.md`；守卫 `tests/functions/test_extern_multiassign_store.al`

## 定案

`CompileMultiAssign` 的 target-Name 路径直接按找到的符号索引发
`Inst_StoreLocal`/`Inst_StoreName`，未走 `CompileAssign` 的
extern/upvalue/global 路由：extern 声明且无同名局部的目标被当成新局部创建并写入。外层绑定因此静默不更新
（写入丢失 + 未赋值外层名 NameError，无诊断）。单变量 `extern a; a = v` 正常，仅多重赋值目标失效。

## 修复

`lang/c/compiler/stmt_assign.cc` `CompileMultiAssign` Name 目标路径：
`symIdx == -1 && externDeclaredNames_.count(name) && CodeFunction` 时改走
`EmitExternStore`（与普通赋值路径同一入口）。upvalue/global 路由、
const 拒绝、extern 全局创建的引导告警全部继承；不创建局部、不触发
OuterNameWasRead 守卫（extern 语义即为写外层）。

三形态覆盖：模块全局（StoreGlobal）、嵌套函数父局部（StoreUpvalue）、
extern 引导创建（NoteExternGlobalCreation 告警 + 全局创建）。

## 验证

- 守卫：三形态写入 + 非 extern 对照（局部遮蔽、外层不动）+ 返回值断言；
- `bash tests/run.sh --only functions,control_flow --fresh` 双轮全绿。
