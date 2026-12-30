# tofix_issue_551 — 类限定父类调用按定义模块解析（#551）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-23 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_551_cross_session_class_binding_super_call_20261222.md`

## 根因

类限定父类调用的目标类在运行期只按裸类名解析并取最近加载的同名类
（`Inst_CallMethodExplicit` 只携带裸类名，`FindClassCodeIndex` 向后扫描）。子类与另一个
模块里的父类同名、覆写被调方法且子类模块后加载时（入口从字节码缓存加载即按 import 书写
顺序加载），`Parent.Method()` 绑定到子类自身的覆写并无限递归。报告方的身份编号假说经
namemod 探针证伪后，由缓存入口加载序取证定位到编译期注册序。

## 修复内容

- 编译器：每个类别名登记其定义模块（`aliasToClassModule_`，5 处注册站点）；
  `EmitParentClassMethodCall` 在定义模块已知时把目标类常量写成 `模块名\x1f类名`
  （单元分隔符不可能出现在类名里）。
- 虚拟机：`CallMethodExplicit` 拆分限定键——先经新的 `FindClassInModuleRange`（按模块
  注册表基址到下一个注册模块基址的代码区间向后扫描）在定义模块内解析；模块未知或类不在
  区间内时回退现有的裸名向后扫描（入口脚本类、函数内局部类的既有形态不变）。报错文案
  使用裸类名。

## 守卫

`tests/class/cross_module_import/test_class_super_call_same_name_parent.al`（报告方
守卫，未改动）；`tests/cache/cross_session_super_call/` 既有夹具；namemod 探针
`tests/cache/cross_session_super_call/namemod/`（假说证伪记录，输出应保持不变）。

## 验证记录（2026-12-23，macOS arm64）

- 同名守卫由三轮全红转三轮全绿。
- class + cache 两类目聚焦套件全绿（含 `tests/cache/cross_session_super_call/` 夹具）。
- namemod 探针三形态输出不变。

## 审计方验收记录（2026-12-30）

守卫 `tests/class/cross_module_import/test_class_super_call_same_name_parent.al` 直跑通过。
