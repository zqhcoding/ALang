# tofix_issue_526 — 循环体内函数定义补前向捕获回填与逐轮重绑

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_526_loop_function_def_capture_20261219.md`

## 根因

循环体内的 `function H() { ... }` 与其名字的赋值形式走了两套不同的绑定路径：

1. 前向捕获预扫描（`ScanForwardLocalNamesStmt`）的 default 分支不含
   `StmtType_Function`——闭包先于定义编译时读不到"未来绑定"，落入运行期名字查找，
   实测 `[AL3001] NameError: undefined module symbol 'H'`。
2. 定义点登记（`CompileFunction` 嵌套函数分支）只做 `AddSymbol`，不走
   `RegisterBlockOwned`——绑定不进循环块作用域，无逐轮重绑与迭代边界冻结。
3. 函数体的"预声明直连子函数"循环只扫函数体直连语句，循环体深处的定义到不了。

## 修复（`lang/c/compiler/`）

1. `symbols.cc`：前向捕获预扫描新增 `StmtType_Function` 分支，具名定义的名字与赋值
   目标一样进入前向局部集合——闭包按前向捕获绑定，定义点登记时
   `ResolveForwardCapturedSlots` 把等待中的捕获改写为槽位捕获。
2. `stmt_assign.cc`：定义点新建绑定时补 `RegisterBlockOwned(funcSymIndex)`——与赋值
   形式同契约：块内新建绑定（块结束死亡、循环体逐轮重建），迭代边界随
   `Inst_CloseSlotUpvalue` 冻结；已存在时仍走"对既有绑定重绑定"（与赋值一致，不隐式
   遮蔽）。
3. `stmt_control.cc`：循环体迭代起点重置候选扫描（`ScanLoopBodyResetCandidates`）把
   具名函数定义纳入——与赋值形式一致，先于定义的读取每轮从干净状态开始，不读到
   上一轮的陈旧绑定。

## 守卫

`tests/control_flow/test_loop_function_def_capture.al`（审计方守卫，未改动）：循环体
内先建闭包再定义函数，两轮闭包各读当轮 `H`（`fns[0]()==0`、`fns[1]()==10`）。

## 语义对齐验证（macOS arm64，release 构建，2026-12-20）

- 审计守卫修复前 RED（NameError）、修复后 PASS。
- 与赋值形式的形状对齐探针全部一致：循环体内自递归具名函数（LoadSelf 规则，
  `sr[0](3)=0`、`sr[1](3)=1`）；同轮先引用后定义（`7,8`）；纯循环局部函数逐轮调用；
  while 体内定义与 while 体内赋值同态（计数变量共享槽位，SPEC §3.4 明文）。
- 分支混合形状（if/else 两分支分别绑定 H、闭包在其后编译）在纯赋值形式下同样失败
  （实测 `expected callable slot, got: void`）——为块级绑定 + 后置前向捕获的既有形状，
  与函数定义无关，未在本单处理面内。
- 聚焦回归 `--only control_flow,functions,error,coroutine,class`：除既有已知红守卫
  （#527 stress 取消、#523 守卫前提冲突、#525 守卫确定性争议、#529）外零失败，
  零新增失败。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §3.4 块级作用域一节补一句：命名函数定义与其名字的赋值
走同一绑定契约（块内新建、逐轮重建、前向捕获当轮值）。

## 待审计方

- 两台远端主机的 control_flow/functions 类目复跑在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

守卫 `tests/control_flow/test_loop_function_def_capture.al` 直跑通过。
