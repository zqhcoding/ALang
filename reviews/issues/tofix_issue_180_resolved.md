# tofix_issue_180 — 闭包读取"闭包创建之后才赋值"的父函数局部：上值收集按声明位置截断（NameError / 跨编译单元漂移）

- **根因**:
  闭包体的名字解析是单遍的：编译闭包表达式时父函数尚未编译到后置赋值语句，
  `sc` 既不在父函数符号池（`FindSymbolInScopeChain` 全链未命中）也不是模块全局，
  于是落到两条既有的退化路径：
  1. 小编译单元：`CompileName`/`CompileCall` 实体路径的 deferred 保底处理
     （`AddSymbol(name)` + `Inst_LoadName`），运行期 `FindLoadedName` 找不到任何
     绑定 → `NameError: not defined symbol: 'sc'`（load_store.cc LoadName）；
  2. 大编译单元：同名模块符号存在（或 extern 兜底建全局）→ `LoadGlobal` 落到
     void 槽位 → 对该名字的方法调用抛 `TypeError: expected object slot for
     LoadAttr, got: void`。
  两条路径都违背 SPEC §6.7"读取自动解析到外层（父函数局部或模块全局）；赋值
  创建局部只取决于是否 `extern`，与名字在同一函数内的出现位置无关"。
  而赋值先于闭包的同形态（含自引用闭包 pre-bind + MakeClosure 时
  "allow SlotInvalid" 的 open-upvalue 捕获）本来就工作。运行期机制完备，缺的
  只是编译期的前向知识。
- **修复**（2026-10-13）:
  编译期前向局部预扫描 + 读取站点前向上值捕获，共四部分：
  1. **预扫描**（`symbols.cc` `PushForwardLocalNames`/`ScanForwardLocalNames*`）：
     进入函数/方法作用域时对 body AST 递归收集"本作用域会赋值的名字"
     （Assign/AugAssign/MultiAssign/TypeDecl 的 Name 目标，排除 `extern` 声明名），
     存入与作用域栈平行的 `forwardLocalNamesStack_`（四站点与
     outerNamesReadStack_ 同步推/弹：module Init、class、method、function）。
     边界：for-in 元素（循环作用域、出循环擦除）、catch 变量（handler 作用域）、
     import 绑定不入集；方法作用域内与类属性同名且未被参数遮蔽的赋值目标是
     隐式 this 存储而非帧槽位，从集合中剔除（否则
     test_closure_capture_local_shadows_attr 的 OwnerBadCall 形态会捕获
     never-written 帧槽）。
   2. **读取捕获**（`expr_name.cc` `CompileName`）：作用域链未命中后、全局层之前，
      `FindForwardLocalDepth(name)`（复用 FindSymbolInScopeChain 的链构造与
      depth=outerScopeSymbolVec_ 下标约定，跳过非函数作用域）命中则
      `UpvalueIndexForName` + `PropagateFreeVar` + `MarkOuterNameRead` +
      `Inst_LoadUpvalue`。父局部因此遮蔽模块全局（与既有链命中捕获同一 LEGB 规则）。
  3. **实体路径捕获**（`expr_call.cc` `CompileCall` 的 `entity.method(...)` 分支，
     即问题单复现的确切站点）：`FindRealLocalIndex`/隐式 this 成员未命中后、
     模块层之前同样前向捕获，实体经 `Inst_LoadUpvalue` 压栈后照常走
     CallMethodImm/CallMethodKw。裸调用路径（`sc(...)`）在链命中捕获分支之前
     加同型分支（全链未命中时 `LoadUpvalue` + DoCall/DoCallKw）。
   4. **运行期诊断**（`load_store.cc` `InstLoadUpvalue`）：前向捕获的 open
      upvalue 别名父帧槽位，赋值执行前槽位为 invalid。闭包在父函数初始化其
      捕获状态之前被调用时，按 LoadLocal/LoadName 同族语义抛
      `NameError: variable '<captured-name>' used before initialization`（名字取自
      `freeVarNames[offset]`），不再让 invalid 槽位流入用户数据。
  捕获语义与既有机制完全复用：MakeClosure 按名字解析第 1 优先级命中父帧
  `symbolIndex`（预扫描不改变父函数符号池布局，pre-bind 路径照旧在编译后置
  赋值时建槽），open upvalue 活别名槽位（帧 vars 预定长、地址稳定），父帧
  return 时 `CloseUpvaluesForFrame` 封闭，活绑定因此跨 return 存续；深度 ≥2 经
  `PropagateFreeVar` 传递、中间闭包按既有 step-2 upvalue 共享转发。
- **守卫**:
  负例 pin 按问题单给定的复现路径改写为正例
  `tests/functions/test_closure_late_upvalue_read_live_binding.al`（全部 assert）：
  返回回调形态（22/23）、注册回调形态（10/15）、父局部遮蔽模块全局的
  早/晚赋值一致性、深度 2 传递捕获、裸前向调用、方法作用域晚赋值。
  同 scope 读取后裸赋值的 read-then-write 指引错误保持
  （树外 scratch 验证：`assignment to 'sc' creates a local, but an outer 'sc'
  was read earlier...`，exit 1）。
- **验证**:
  - `tests/run.sh --fresh --only basic,parser,functions,class,type_annot,
    control_flow,module,error,exception`：两轮 359/359 全绿。
  - `tests/run.sh --fresh`（全量 3 轮）：1139/1139、1117/1117、247/247 全绿。
  - `tests/run.sh --fresh --double --only functions,class,module`：缓存创建/加载
    两轮 143/143 全绿（freeVarNames 序列化往返无漂移）。
  - 行为变化说明：父函数内"晚赋值 + 同名模块全局"形态的闭包读取从
    LoadGlobal（旧：读到全局值）变为捕获父局部（spec §6.7 赋值创建局部 + LEGB），
    与"早赋值"形态一致。这正是问题单要求的跨形态、跨编译单元一致性。
