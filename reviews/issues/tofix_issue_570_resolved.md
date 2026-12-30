# tofix_issue_570 — getattr 解析跨模块继承方法（#570）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-25 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_570_getattr_cross_module_inherited_method_20261225.md`

## 根因

跨模块继承的方法不走实例属性槽：同模块基类的方法在编译期合入子类方法表，实例化时随
类体初始化克隆进实例 attrs（`vars`/`dir` 因此能枚举到）；跨模块基类的方法由
`LinkClassMethods`（InstDefineClass 的一次性链接）运行期写入类 Code 的
`methodTableFlat`，编译器无法为它们生成实例槽绑定。属性读与 `hasattr`
（`HasObjectAttr`）都有方法表回退，唯独 `getattr`（`FindObjectAttr`）读完 attrs 即返回
absent，两参形态抛 `AttributeError`、三参形态吞成 default——反射面与访问面不一致。

## 修复内容

- 新增共享助手 `IsClassMethod` / `FindClassMethodValue`（`call.cc`，声明在 `vm.h`）：
  统一按平铺方法表判定与构造未绑定函数值（绑定到方法定义类的模块，与属性读慢路径同一
  形态）。`HasObjectAttr` 的存在性判定、`FindObjectAttr` 的回退、`InstLoadAttr`
  方法值慢路径（`attr.cc`）三处收敛到同一表面；助手调用点持有容器锁
  （属性读慢路径原先无锁读方法表，现补上）。
- `dir`/`vars`（`intrinsics.cc`）枚举补上运行期链接的方法表项：跳过 attrs 已有项
  （同模块方法构造时已克隆进实例槽）、外部枚举继续剔除 `_` 私有名；`vars` 以
  `FindClassMethodValue` 的函数值快照。修复前 `dir(s)`/`vars(s)` 对跨模块继承方法
  返回空（实测），与 hasattr=true、点号读可用相矛盾（规范 7.4.2：反射内建与属性访问
  读取同一存储）。

## 守卫

`tests/class/test_class_inherit_cross_module_getattr_method.al` 扩展断言：getattr
值以接收者派发（模块子类与入口脚本子类）、三参 default 与两参抛错形态、
`dir`/`vars` 列出继承方法且 `vars` 值可派发。

## 验证记录（2026-12-25，macOS 本地）

- 修复前：复现用例第 32 行 `AttributeError: class 'Sub' has no attribute 'M'`（退出码 1）；
  探针实测 `vars`/`dir` 对跨模块实例为空、hasattr 为 true。
- 修复后：复现用例 PASS；探针实测同模块与跨模块的 `getattr(x, "M")(x)`、点号读
  `x.M`、`vars(x)["M"](x)` 全部返回 1，`dir` 均列出方法名；三参 default 与两参
  抛错形态不变。
- 聚焦回归：`--only class,module,coroutine,functions` 1371/1371 全绿；
  `--only class/cross_module_import` 48/48；SPEC 473/473（主轮与 Single-Worker 轮）。
- 跨文件改动（`vm.h`）以提交树验证：提交时工作区无其他未提交内容（另一单的进行中
  修改已 stash），提交后 `git status` 干净即提交树与已验证树逐字节一致。

## 审计方验收记录（2026-12-30）

守卫 `tests/class/test_class_inherit_cross_module_getattr_method.al` 在四种调度模式下通过。
