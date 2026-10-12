# tofix_issue_151 — 属性名与内置函数撞名时裸成员读取直接 NameError（属性不可达）

- **根因**: 裸成员解析在接收者非真局部时命中全局层——而内置函数占据模块符号池
  头部，`FindGlobalSymbolIndex("input")` 返回 intrinsic 槽位下标，发射
  `LoadGlobal <intrinsic idx>` → VM 运行期 `NameError: undefined module
  symbol 'input'`。三个实体路径同病：调用接收者（CompileCall 属性被调者的
  `FindRealLocalIndex → FindGlobalSymbolIndex` 链，compiler.cc ~6964）、
  赋值接收者（CompileAssign Attribute 目标三层解析，~1373）、裸名读取
  （CompileName 的 class-member 分支被 local-pool 内联条目先截获的形态）。
  `this.input` 正常。违反 SPEC §7.5.7 读取等价性；§7.5.8 只规定了裸**调用**
  的内置优先。
- **修复**（`d508a146`，`lang/c/compiler/compiler.{h,cc}` + SPEC §7.5.8）:
  ① 新增 `IsEnclosingClassMember(name)`——名字是外围类属性或方法、且无参数
  /真局部遮蔽时成立；调用/赋值接收者解析跳过全局层，落穿 scope-chain class
  分支经隐式 this 加载（三实体路径对齐，属主定案的「属性优先」语义）。
  ② 调用形态逃逸通道：`builtin.<intrinsic>(...)` 在 CompileCall 属性分支
  早期识别（`builtin` 非用户绑定时），发射与裸内置调用一致的
  `LoadIntrin + args + CallIntrin` 序列（recover 守卫与 kw 拒绝同裸形态）。
  ③ SPEC §7.5.8 补「裸成员读取/调用的接收者属性优先」与 `builtin.` 通道。
- **验证**: 守卫 `tests/class/test_class_builtin_name_collision_read.al`
  RED → GREEN 并扩展退路断言（attr `str` 撞名：裸读得属性值、
  `builtin.str(42) == "42"`、`builtin.len("abcd") == 4`）；win-host 实机通过；
  聚焦回归 class/basic/functions/module/type_annot/control_flow 通过。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 plan.md 7.7）
