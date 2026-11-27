# tofix_issue_118: `co` kwargs 静态解析分叉（遮蔽/重绑定三形态）+ spawn 缺参时没有元数检查

- **根因**: ① CompileCo kwargs 分支仅按 `funcNameToCodeIndex_` 静态解析，
  缺失普通调用路径的作用域链防护。名字被参数/局部遮蔽（形态 A）、被外层
  作用域绑定遮蔽（闭包捕获）、或模块级函数槽被重绑定（形态 C）时，静态
  校验对象与 InstCo 实际启动的运行期槽位分叉（静默错绑或误导性错误）；
  ② SpawnCoroFromStack 只查超出方向（`argsSize > paramsSize`），缺参方向
  不填默认值也不报错，缺参槽保持未初始化，故障延迟到被调函数体首读参数
  （F-2）。
- **修复**: ① CompileCo kwargs 分支增加三道编译期拒绝（消息以既有指引文案
  为前缀、注明分叉原因）：函数作用域 local/param 遮蔽（`FindSymbolIndex` +
  `IsOuterScopeSymbol` 门控，与普通调用同条件）、外层作用域绑定遮蔽
  （`FindSymbolInScopeChain` depth>0 且外层 `localDeclNames` 含实名，与
  闭包捕获判据同源）、模块级重绑定（新增 `moduleFuncRebindNames_` 集合：
  CompileAssign/AugAssign/multi-assign/import 绑定/for-in 元素/TypeDecl/
  StdCin/catch/extern 全局写出共 15 个模块级名字写入站点经
  `NoteModuleFuncRebind` 记录，仅记录「函数定义之后的赋值」避免先赋值后
  定义的假阳性）。② SpawnCoroFromStack 在两分支绑定后补缺参循环：有声明
  默认值按 `ConvertConstType` 填补（与 CallCode 契约一致），无默认值在
  spawn 点抛 `missing required argument '<name>' for function|method '<name>'`
  （抛出前保持 GcUnref 平衡）；方法分支（vars[0]=this）做了同样的修复。
- **验证**: 审计方写的三枚 RED 守卫全部转绿（shadow/rebind 引导错误 + spawn 点
  `missing required argument 'b' for function 'f'`）；新增闭包捕获遮蔽守卫
  转绿；假阳性探针全部通过：先赋值后定义（`g = 5` 前置）、函数体内 co kwargs
  引用模块函数、嵌套函数引用模块函数、普通调用重绑定（plain 调用不受影响）、
  既有 `test_co_call_kwargs` 七种形态 + negative 全部通过；SPEC §13.1 同步
  （解析约束 + spawn 元数契约）。
- **状态**: tofix（待审计方验收）
- **审计方验收（2026-10-02）**: resolved。四守卫（shadow/rebind/spawn arity/闭包
  捕获）在 3 模式矩阵中 rc 与消息全绿；假阳性探针 4/4（先赋值后定义/函数体内 co
  kwargs/嵌套函数引用/普通调用重绑定不受影响）；15+1 个名字写入站点逐一核对，无
  遗漏（1261 由尾注覆盖、__tmp 内部名豁免）；spawn 缺参契约与 CallCode 保持一致。
  观察项（不阻塞）：graph/class 定义遮蔽函数名的情况未追踪（运行期可见 TypeError，
  属诊断信息的边角场景）；定义后重绑定再重定义会触发假阳性拒绝（保守、安全方向）。
  全量套件两轮 1066/1066 ×2。
