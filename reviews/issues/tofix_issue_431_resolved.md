# tofix_issue_431 — 跨模块继承的方法在 hasattr 上不可见，入口脚本子类无法分发（#431）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-04 开发方修复完成，待审计方验收；2027-01-01 开发方补建本修复单并复核守卫）
- **对应缺陷单**: `reviews/issues/issue_431_class_inherit_cross_module_hasattr_20261204.md`

## 根因

两个失效面各有自己的根因。

入口脚本子类调用继承方法抛 AttributeError：编译器的跨模块基类处理（`lang/c/compiler/stmt_class.cc`）只把父类的属性名并入
子类，遇到方法名直接跳过；同模块基类处理把属性名与方法名都并入子类。子类的方法名集合因此缺少跨模块继承的方法，入口脚本
子类的方法分发找不到它。

hasattr 对跨模块继承的方法返回 false：`VM::HasObjectAttr` 只查实例属性槽。跨模块继承的方法由运行期链接写入类方法表
`methodTableFlat`，不进入实例属性槽；属性读取在实例属性槽未命中时回退到类方法表，hasattr 没有这一步回退。反射与访问因此
读的不是同一份存储。

## 修复内容

提交 `ad428b407`（2026-12-04），两处修改对应两个根因。

- 编译器：跨模块基类处理把父类的 `classMethodNames` 并入子类的 `classMethodNames`，与同模块基类处理一致。继承方法进入
  子类的方法名集合，入口脚本子类的方法分发包含它。
- 运行时：`HasObjectAttr` 在实例属性槽未命中时回退到类方法表，与属性读取读同一份存储。当前树上这一步回退由共享助手
  `IsClassMethod` 完成，hasattr、getattr 与属性读取慢路径共用它。

没有改动守卫用例。

## 守卫

`tests/class/test_class_inherit_cross_module_hasattr.al`，父类模块是 `tests/class/hasattr_cross_module_inherit_lib.al`。守卫覆盖
模块内子类的 hasattr 与继承方法调用，以及入口脚本子类的 hasattr 与继承方法调用。

## 验证记录（macOS arm64，release 构建，2027-01-01）

- 守卫直跑通过，退出码 0，输出 `PASS: cross-module inherited methods resolve and report through hasattr`。
- `bash tests/run.sh --only class,module,functions --fresh`：主轮、单 worker 轮、强制并行轮各 204/204。同模块继承的既有用例
  （`tests/class/test_class_inherit_cross_class_method.al`、`tests/class/test_cross_file_inherit.al`）与跨模块继承的 getattr
  用例（`tests/class/test_class_inherit_cross_module_getattr_method.al`）都在其中。

## 审计方验收记录（2027-01-02）

守卫 `tests/class/test_class_inherit_cross_class_method.al`、`test_class_inherit_cross_module_getattr_method.al`、
`test_class_inherit_cross_module_hasattr.al`、`test_cross_file_inherit.al` 在三平台全量套件运行的每一轮通过（macOS arm64、
Linux x86_64、Windows x64 各 3 轮）。修复经代码审读确认：跨模块继承的方法进入子类的属性查找路径，入口脚本定义的子类按方法表分发。
